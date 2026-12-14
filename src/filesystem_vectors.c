
/*
** Original smbfs by Olaf Barthel and contributors.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

#include "smbfs.h"
#include <exec/exectags.h>
#include "filesystem_vectors.h"

// --

/* The mount process owns the socket and serializes filesystem operations.
 * DOS invokes these vectors in the calling task, so submit work to the owner.
 */
static int32
send_action ( struct FileSystemVectorPort *port, int32 *error, S32 action,
	S32 arg1, S32 arg2, S32 arg3, S32 arg4 )
{
	S32 result;

	if ( FindTask ( NULL ) == port->MP.mp_SigTask )
	{
		*error = ERROR_OBJECT_IN_USE;

		return ( DOSFALSE );
	}

	result = DoPkt ( &port->MP, action, arg1, arg2, arg3, arg4, 0 );
	*error = IoErr ();

	return ( result );
}

// --

static BOOL
copy_packet_name ( U8 *buffer, CONST_STR name, int32 *error )
{
	size_t length;

	length = strlen ( name );

	if ( length > UINT8_MAX )
	{
		*error = ERROR_INVALID_COMPONENT_NAME;

		return ( FALSE );
	}

	buffer[0] = (U8)length;
	memcpy ( buffer + 1, name, length + 1 );

	return ( TRUE );
}

// --

static struct Lock *
vector_lock ( struct FileSystemVectorPort *port, int32 *error, struct Lock *parent, CONST_STR name,
	int32 mode )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];

	if ( ! copy_packet_name ( packet_name, name, error ) )
	{
		return ( NULL );
	}

	return ( BADDR ( send_action ( port, error, ACTION_LOCATE_OBJECT,
		MKBADDR ( parent ), MKBADDR ( packet_name ), mode, 0 ) ) );
}

// --

static int32
vector_unlock ( struct FileSystemVectorPort *port, int32 *error, struct Lock *lock )
{
	return ( send_action ( port, error, ACTION_FREE_LOCK, MKBADDR ( lock ), 0, 0, 0 ) );
}

// --

static struct Lock *
vector_dup_lock ( struct FileSystemVectorPort *port, int32 *error, struct Lock *lock )
{
	return ( BADDR ( send_action ( port, error, ACTION_COPY_DIR, MKBADDR ( lock ), 0, 0, 0 ) ) );
}

// --

static struct Lock *
vector_create_dir ( struct FileSystemVectorPort *port, int32 *error, struct Lock *parent, CONST_STR name )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];

	if ( ! copy_packet_name ( packet_name, name, error ) )
	{
		return ( NULL );
	}

	return ( BADDR ( send_action ( port, error, ACTION_CREATE_DIR, MKBADDR ( parent ), MKBADDR ( packet_name ), 0, 0 ) ) );
}

// --

static struct Lock *
vector_parent_dir ( struct FileSystemVectorPort *port, int32 *error, struct Lock *lock )
{
	return ( BADDR ( send_action ( port, error, ACTION_PARENT, MKBADDR ( lock ), 0, 0, 0 ) ) );
}

// --

static struct Lock *
vector_dup_lock_from_file ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh )
{
	return ( BADDR ( send_action ( port, error, ACTION_COPY_DIR_FH, (S32)fh->fh_Arg1, 0, 0, 0 ) ) );
}

// --

static int32
vector_open_from_lock ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh,
	struct Lock *lock )
{
	return ( send_action ( port, error, ACTION_FH_FROM_LOCK, MKBADDR ( fh ), MKBADDR ( lock ), 0, 0 ) );
}

// --

static struct Lock *
vector_parent_of_file ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh )
{
	return ( BADDR ( send_action ( port, error, ACTION_PARENT_FH, (S32)fh->fh_Arg1, 0, 0, 0 ) ) );
}

// --

static int32
vector_open ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh, struct Lock *parent,
	CONST_STR name, int32 mode )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];

	if ( ! copy_packet_name ( packet_name, name, error ) )
	{
		return ( DOSFALSE );
	}

	return ( send_action ( port, error, mode, MKBADDR ( fh ), MKBADDR ( parent ), MKBADDR ( packet_name ), 0 ) );
}

// --

static int32
vector_close ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh )
{
	return ( send_action ( port, error, ACTION_END, (S32)fh->fh_Arg1, 0, 0, 0 ) );
}

// --

static int32
vector_delete ( struct FileSystemVectorPort *port, int32 *error, struct Lock *parent, CONST_STR name )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];

	if ( ! copy_packet_name ( packet_name, name, error ) )
	{
		return ( DOSFALSE );
	}

	return ( send_action ( port, error, ACTION_DELETE_OBJECT,
		MKBADDR ( parent ), MKBADDR ( packet_name ), 0, 0 ) );
}

// --

static int32
vector_read ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh, STRPTR buffer,
	int32 length )
{
	S32 result;
	result = send_action ( port, error, ACTION_READ, (S32)fh->fh_Arg1, (S32)(uintptr_t)buffer, length, 0 );

	if ( *error != 0 )
	{
		return ( -1 );
	}

	return ( result );
}

// --

static int32
vector_write ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh, STRPTR buffer,
	int32 length )
{
	S32 result;
	result = send_action ( port, error, ACTION_WRITE, (S32)fh->fh_Arg1, (S32)(uintptr_t)buffer, length, 0 );

	if ( *error != 0 )
	{
		return ( -1 );
	}

	return ( result );
}

// --

static int32
vector_change_lock_mode ( struct FileSystemVectorPort *port, int32 *error, struct Lock *lock, int32 mode )
{
	return ( send_action ( port, error, ACTION_CHANGE_MODE, CHANGE_LOCK, MKBADDR ( lock ), mode, 0 ) );
}

// --

static int32
vector_change_file_mode ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *fh,
	int32 mode )
{
	return ( send_action ( port, error, ACTION_CHANGE_MODE, CHANGE_FH, MKBADDR ( fh ), mode, 0 ) );
}

// --

static int32
vector_set_date ( struct FileSystemVectorPort *port, int32 *error, struct Lock *parent, CONST_STR name,
	const struct DateStamp *date )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];

	if ( ! copy_packet_name ( packet_name, name, error ) )
	{
		return ( DOSFALSE );
	}

	return ( send_action ( port, error, ACTION_SET_DATE,
		0, MKBADDR ( parent ), MKBADDR ( packet_name ), (S32)(uintptr_t)date ) );
}

// --

static int32
vector_set_protection ( struct FileSystemVectorPort *port, int32 *error, struct Lock *parent,
	CONST_STR name, uint32 mask )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];

	if ( ! copy_packet_name ( packet_name, name, error ) )
	{
		return ( DOSFALSE );
	}

	return ( send_action ( port, error, ACTION_SET_PROTECT,
		0, MKBADDR ( parent ), MKBADDR ( packet_name ), (S32)mask ) );
}

// --

static int32
vector_set_comment ( struct FileSystemVectorPort *port, int32 *error, struct Lock *parent, CONST_STR name,
	CONST_STR comment )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];
	_Alignas(U32) U8 packet_comment[UINT8_MAX + 2];

	if ( ( ! copy_packet_name ( packet_name, name, error ) )
		 || ( ! copy_packet_name ( packet_comment, comment, error ) ) )
	{
		return ( DOSFALSE );
	}

	return ( send_action ( port, error, ACTION_SET_COMMENT,
		0, MKBADDR ( parent ), MKBADDR ( packet_name ), MKBADDR ( packet_comment ) ) );
}

// --

static int32
vector_rename ( struct FileSystemVectorPort *port, int32 *error, struct Lock *source, CONST_STR name,
	struct Lock *target, CONST_STR new_name )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];
	_Alignas(U32) U8 packet_new_name[UINT8_MAX + 2];

	if ( ( ! copy_packet_name ( packet_name, name, error ) )
		 || ( ! copy_packet_name ( packet_new_name, new_name, error ) ) )
	{
		return ( DOSFALSE );
	}

	return ( send_action ( port, error, ACTION_RENAME_OBJECT,
		MKBADDR ( source ), MKBADDR ( packet_name ), MKBADDR ( target ), MKBADDR ( packet_new_name ) ) );
}

// --

static int32
vector_same_lock ( struct FileSystemVectorPort *port, int32 *error, struct Lock *lock, struct Lock *other )
{
	return ( send_action ( port, error, ACTION_SAME_LOCK, MKBADDR ( lock ), MKBADDR ( other ), 0, 0 ) );
}

// --

static int32
vector_filesystem_attr ( struct FileSystemVectorPort *port, int32 *error, struct TagItem *tags )
{
	return ( send_action ( port, error, ACTION_FILESYSTEM_ATTR, (S32)(uintptr_t)tags, 0, 0, 0 ) );
}

// --

static int32
vector_volume_info ( struct FileSystemVectorPort *port, int32 *error, struct InfoData *info )
{
	return ( send_action ( port, error, ACTION_INFO, 0, MKBADDR ( info ), 0, 0 ) );
}

// --

static int32
vector_device_info ( struct FileSystemVectorPort *port, int32 *error, struct InfoData *info )
{
	return ( send_action ( port, error, ACTION_DISK_INFO, MKBADDR ( info ), 0, 0, 0 ) );
}

// --

static int32
vector_write_protect ( struct FileSystemVectorPort *port, int32 *error, int32 enable, uint32 key )
{
	return ( send_action ( port, error, ACTION_WRITE_PROTECT, enable, (S32)key, 0, 0 ) );
}

// --

static int32
vector_relabel ( struct FileSystemVectorPort *port, int32 *error, CONST_STR name )
{
	_Alignas(U32) U8 packet_name[UINT8_MAX + 2];

	if ( ! copy_packet_name ( packet_name, name, error ) )
	{
		return ( DOSFALSE );
	}

	return ( send_action ( port, error, ACTION_RENAME_DISK, MKBADDR ( packet_name ), 0, 0, 0 ) );
}

// --

static int64
send_action64 ( struct FileSystemVectorPort *port, int32 *error, S32 action,
	S32 arg1, S64 arg2, S32 arg3, S32 arg4, S64 arg5 )
{
	struct StandardPacket64 request;
	struct MsgPort *reply_port;

	if ( FindTask ( NULL ) == port->MP.mp_SigTask )
	{
		*error = ERROR_OBJECT_IN_USE;

		return ( -1 );
	}

	reply_port = AllocSysObjectTags ( ASOT_PORT, ASOPORT_AllocSig, TRUE, TAG_END );

	if ( reply_port == NULL )
	{
		*error = ERROR_NO_FREE_STORE;

		return ( -1 );
	}

	memset ( &request, 0, sizeof ( request ) );

	request.sp_Msg.mn_Node.ln_Name = (STR)&request.sp_Pkt;
	request.sp_Msg.mn_ReplyPort = reply_port;
	request.sp_Msg.mn_Length = sizeof ( request );
	request.sp_Pkt.dp_Link = &request.sp_Msg;
	request.sp_Pkt.dp_Port = reply_port;
	request.sp_Pkt.dp_Type = action;
	request.sp_Pkt.dp_Res0 = DP64_INIT;
	request.sp_Pkt.dp_Arg1 = arg1;
	request.sp_Pkt.dp_Arg2 = arg2;
	request.sp_Pkt.dp_Arg3 = arg3;
	request.sp_Pkt.dp_Arg4 = arg4;
	request.sp_Pkt.dp_Arg5 = arg5;

	/* Some DOS versions dispatch DoPkt64 through the vector table. */
	PutMsg ( &port->MP, &request.sp_Msg );

	WaitPort ( reply_port );

	GetMsg ( reply_port );

	FreeSysObject ( ASOT_PORT, reply_port );

	*error = request.sp_Pkt.dp_Res2;

	return ( request.sp_Pkt.dp_Res0 == DP64_INIT ? request.sp_Pkt.dp_Res1 : -1 );
}

// --

static int32
vector_change_file_position ( struct FileSystemVectorPort *port, int32 *error,
	struct FileHandle *file, int32 mode, int64 position )
{
	S64 result;

	result = send_action64 ( port, error, ACTION_CHANGE_FILE_POSITION64, file->fh_Arg1, position, mode, 0, 0 );

	return ( *error == 0 && result != 0 ? DOSTRUE : DOSFALSE );
}

// --

static int32
vector_change_file_size ( struct FileSystemVectorPort *port, int32 *error,
	struct FileHandle *file, int32 mode, int64 size )
{
	S64 result;

	result = send_action64 ( port, error, ACTION_CHANGE_FILE_SIZE64, file->fh_Arg1, size, mode, 0, 0 );

	return ( *error == 0 && result != 0 ? DOSTRUE : DOSFALSE );
}

// --

static int64
vector_get_file_position ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *file )
{
	return ( send_action64 ( port, error, ACTION_GET_FILE_POSITION64, file->fh_Arg1, 0, 0, 0, 0 ) );
}

// --

static int64
vector_get_file_size ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *file )
{
	return ( send_action64 ( port, error, ACTION_GET_FILE_SIZE64, file->fh_Arg1, 0, 0, 0, 0 ) );
}

// --

static int32
vector_flush ( struct FileSystemVectorPort *port, int32 *error )
{
	return ( send_action ( port, error, ACTION_FLUSH, 0, 0, 0, 0 ) );
}

// --

static int32
vector_same_file ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *first, struct FileHandle *second )
{
	return ( send_action ( port, error, ACTION_SAME_FH, first->fh_Arg1, second->fh_Arg1,
		(S32)(uintptr_t)first, (S32)(uintptr_t)second ) );
}

// --

static struct ExamineData *
vector_examine_object ( struct FileSystemVectorPort *port, int32 *error, struct Lock *lock, CONST_STR name )
{
	return ( (struct ExamineData *)(uintptr_t)send_action ( port, error, ACTION_EXAMINEDATA_OBJ,
		(S32)(uintptr_t)lock, (S32)(uintptr_t)name, 0, 0 ) );
}

// --

static struct ExamineData *
vector_examine_lock ( struct FileSystemVectorPort *port, int32 *error, struct Lock *lock )
{
	return ( (struct ExamineData *)(uintptr_t)send_action ( port, error, ACTION_EXAMINEDATA, (S32)(uintptr_t)lock, 0, 0, 0 ) );
}

// --

static struct ExamineData *
vector_examine_file ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *file )
{
	return ( (struct ExamineData *)(uintptr_t)send_action ( port, error, ACTION_EXAMINEDATA_FH,
		file->fh_Arg1, (S32)(uintptr_t)file, 0, 0 ) );
}

// --

static int32
vector_examine_dir ( struct FileSystemVectorPort *port, int32 *error, struct PRIVATE_ExamineDirContext *context )
{
	return ( send_action ( port, error, ACTION_EXAMINEDATA_DIR, (S32)(uintptr_t)context, 0, 0, 0 ) );
}

// --

static int32
vector_lock_record ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *file,
	int64 offset, int64 length, uint32 mode, uint32 timeout )
{
	S64 result;

	result = send_action64 ( port, error, ACTION_LOCK_RECORD64, (S32)(uintptr_t)file,
		offset, (S32)mode, (S32)timeout, length );

	return ( *error == 0 && result != 0 ? DOSTRUE : DOSFALSE );
}

// --

static int32
vector_unlock_record ( struct FileSystemVectorPort *port, int32 *error, struct FileHandle *file,
	int64 offset, int64 length )
{
	S64 result;

	result = send_action64 ( port, error, ACTION_FREE_RECORD64, (S32)(uintptr_t)file, offset, 0, 0, length );

	return ( *error == 0 && result != 0 ? DOSTRUE : DOSFALSE );
}

// --

/* Keep DOS emulation available for the optional notification operations. */
static int32
unsupported_action ( int32 *error )
{
	*error = ERROR_ACTION_NOT_KNOWN;

	return ( DOSFALSE );
}

// --

static int32
unsupported_owner ( struct FileSystemVectorPort *port, int32 *error, struct Lock * lock, CONST_STR name,
	uint32 owner )
{
	(void)port;
	(void)lock;
	(void)name;
	(void)owner;

	return ( unsupported_action ( error ) );
}

// --

static int32
unsupported_soft_link ( struct FileSystemVectorPort *port, int32 *error, struct Lock * lock,
	CONST_STR name, CONST_STR target )
{
	(void)port;
	(void)lock;
	(void)name;
	(void)target;

	return ( unsupported_action ( error ) );
}

// --

static int32
unsupported_hard_link ( struct FileSystemVectorPort *port, int32 *error, struct Lock * lock,
	CONST_STR name, struct Lock * target )
{
	(void)port;
	(void)lock;
	(void)name;
	(void)target;

	return ( unsupported_action ( error ) );
}

// --

static int32
unsupported_read_link ( struct FileSystemVectorPort *port, int32 *error, struct Lock * lock,
	CONST_STR name, STRPTR buffer, int32 length )
{
	(void)port;
	(void)lock;
	(void)name;
	(void)buffer;
	(void)length;

	*error = ERROR_ACTION_NOT_KNOWN;

	return ( -1 );
}

// --

static int32
unsupported_inhibit ( struct FileSystemVectorPort *port, int32 *error, int32 enable )
{
	(void)port;
	(void)enable;

	return ( unsupported_action ( error ) );
}

// --

static int32
unsupported_format ( struct FileSystemVectorPort *port, int32 *error, CONST_STR name, uint32 type,
	uint32 spare )
{
	(void)port;
	(void)name;
	(void)type;
	(void)spare;

	return ( unsupported_action ( error ) );
}

// --

static int32
unsupported_serialize ( struct FileSystemVectorPort *port, int32 *error )
{
	(void)port;

	return ( unsupported_action ( error ) );
}

// --

static int32
unsupported_notify ( struct FileSystemVectorPort *port, int32 *error, struct NotifyRequest * request )
{
	(void)port;
	(void)request;

	return ( unsupported_action ( error ) );
}

// --

const struct FileSystemVectors smbfs_filesystem_vectors =
{
	.StructSize = sizeof ( struct FileSystemVectors ),
	.Version = FS_VECTORPORT_VERSION,
	.FSLock = vector_lock,
	.FSUnLock = vector_unlock,
	.FSDupLock = vector_dup_lock,
	.FSCreateDir = vector_create_dir,
	.FSParentDir = vector_parent_dir,
	.FSDupLockFromFH = vector_dup_lock_from_file,
	.FSOpenFromLock = vector_open_from_lock,
	.FSParentOfFH = vector_parent_of_file,
	.FSOpen = vector_open,
	.FSClose = vector_close,
	.FSDelete = vector_delete,
	.FSRead = vector_read,
	.FSWrite = vector_write,
	.FSChangeFilePosition = vector_change_file_position,
	.FSChangeFileSize = vector_change_file_size,
	.FSGetFilePosition = vector_get_file_position,
	.FSGetFileSize = vector_get_file_size,
	.FSChangeLockMode = vector_change_lock_mode,
	.FSChangeFileMode = vector_change_file_mode,
	.FSSetDate = vector_set_date,
	.FSSetProtection = vector_set_protection,
	.FSSetComment = vector_set_comment,
	.FSRename = vector_rename,
	.FSSameLock = vector_same_lock,
	.FSFileSystemAttr = vector_filesystem_attr,
	.FSVolumeInfoData = vector_volume_info,
	.FSDeviceInfoData = vector_device_info,
	.FSWriteProtect = vector_write_protect,
	.FSRelabel = vector_relabel,
	.FSFlush = vector_flush,
	.FSSameFile = vector_same_file,
	.FSExamineObj = vector_examine_object,
	.FSExamineLock = vector_examine_lock,
	.FSExamineFile = vector_examine_file,
	.FSExamineDir = vector_examine_dir,
	.FSLockRecord = vector_lock_record,
	.FSUnLockRecord = vector_unlock_record,
	.FSSetGroup = unsupported_owner,
	.FSSetUser = unsupported_owner,
	.FSCreateSoftLink = unsupported_soft_link,
	.FSCreateHardLink = unsupported_hard_link,
	.FSReadSoftLink = unsupported_read_link,
	.FSInhibit = unsupported_inhibit,
	.FSFormat = unsupported_format,
	.FSSerialize = unsupported_serialize,
	.FSAddNotify = unsupported_notify,
	.FSRemoveNotify = unsupported_notify,
	.FSReserved1 = NULL,
	.FSReserved3 = NULL,
	.End_Marker = -1
};
