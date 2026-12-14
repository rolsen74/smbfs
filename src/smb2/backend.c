
/*
** Original smbfs by Olaf Barthel and contributors.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

#include "smbfs.h"
#include "smb_backend.h"

#include <fcntl.h>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-raw.h>

struct smb2_mount
{
	smba_server_t backend;
	struct smb2_context *context;
	struct smb2_file *files;
	S32 timeout;
};

struct smb2_file
{
	smba_file_t backend;
	struct smb2_mount *server;
	struct smb2_file *next;
	struct smb2fh *handle;
	struct smb2dir *entries;
	struct smb2dirent *next_entry;
	STR path;
	S32 position;
	BOOL directory;
	BOOL writable;
};

struct smb2_completion
{
	S32 status;
	BOOL done;
};

/* The AmigaOS libsmb2 build supplies poll() over newlib's descriptors. */
struct pollfd
{
	int fd;
	short events;
	short revents;
};

extern int poll(struct pollfd *fds, unsigned int count, int timeout);

#define LOCK_SHARED    0x01
#define LOCK_EXCLUSIVE 0x02
#define LOCK_RELEASE   0x04
#define LOCK_IMMEDIATE 0x10

static const struct smba_operations smb2_operations;

// --

static S32
fail ( S32 * error, S32 code )
{
	*error = code;

	return ( -1 );
}

// --

static S32
check_result ( S32 result, S32 * error )
{
	if ( result < 0 )
	{
		return ( fail ( error, -result ) );
	}

	return ( result );
}

// --

static S32
context_error ( struct smb2_context * context )
{
	S32 code;

	code = nterror_to_errno ( (U32)smb2_get_nterror ( context ) );

	return ( code > 0 ? code : EIO );
}

// --

/* AmigaDOS supplies Latin-1. libsmb2 supplies and accepts UTF-8. */
static STR
encode_path ( CONST_STR path )
{
	STR result;
	STR out;
	size_t length;

	while ( *path == '\\' || *path == '/' )
	{
		path++;
	}

	length = strlen ( path );

	if ( length > ( SIZE_MAX - 1 ) / 2 )
	{
		return ( NULL );
	}

	result = malloc ( length * 2 + 1 );

	if ( ! result )
	{
		return ( NULL );
	}

	out = result;

	while ( *path )
	{
		U8 ch;

		ch = (U8)*path++;

		if ( ch >= 0x80 )
		{
			*out++ = 0xc0 | ( ch >> 6 );
			*out++ = 0x80 | ( ch & 0x3f );
		}
		else
		{
			*out++ = ch == '\\' ? '/' : ch;
		}
	}

	*out = '\0';

	return ( result );
}

// --

static BOOL
decode_name ( CONST_STR name, STR output, size_t capacity )
{
	size_t length;

	length = 0;

	while ( *name )
	{
		U8 ch;

		ch = (U8)*name++;

		if ( ch >= 0x80 )
		{
			U8 next;

			next = (U8)*name;

			if ( ( ch < 0xc2 ) || ( ch > 0xc3 ) || ( ( next & 0xc0 ) != 0x80 ) )
			{
				return ( FALSE );
			}

			name++;
			ch = ( ( ch & 3 ) << 6 ) | ( next & 0x3f );
		}

		if ( length + 1 >= capacity )
		{
			return ( FALSE );
		}

		output[length++] = ch;
	}

	output[length] = '\0';

	return ( TRUE );
}

// --

static void
destroy_connection ( struct smb2_mount * server )
{
	struct smb2_file * file;

	for ( file = server->files; file; file = file->next )
	{
		if ( file->entries )
		{
			smb2_closedir ( server->context, file->entries );
			file->entries = NULL;
		}

		file->handle = NULL;
	}

	smb2_destroy_context ( server->context );

	server->context = NULL;
}

// --

static void
complete_raw ( struct smb2_context * context, int status, void * data, void * opaque )
{
	struct smb2_completion * completion;

	(void)context;
	(void)data;

	completion = opaque;
	completion->status = status;
	completion->done = TRUE;
}

// --

static S32
wait_completion ( struct smb2_context * context, const struct smb2_completion * completion, U64 deadline )
{
	struct pollfd fd;
	U64 now;
	S32 result;
	S32 wait_ms;

	while ( ! completion->done )
	{
		if ( SetSignal ( 0, 0 ) & SIGBREAKF_CTRL_C )
		{
			return ( -EINTR );
		}

		now = get_uptime_microseconds ();

		if ( now >= deadline )
		{
			return ( -ETIMEDOUT );
		}

		wait_ms = min ( ( deadline - now + 999 ) / 1000, 200 );
		fd.fd = smb2_get_fd ( context );
		fd.events = smb2_which_events ( context );
		fd.revents = 0;

		result = poll ( &fd, 1, wait_ms );

		if ( result < 0 )
		{
			return ( -errno );
		}

		if ( smb2_service ( context, fd.revents ) < 0 && ! completion->done )
		{
			return ( -EIO );
		}
	}

	return ( 0 );
}

// --

static S32
wait_raw ( struct smb2_mount * server, struct smb2_pdu * request,
		   struct smb2_completion * completion, S32 * error )
{
	S32 result;

	if ( ! request )
	{
		return ( fail ( error, context_error ( server->context ) ) );
	}

	smb2_queue_pdu ( server->context, request );

	result = wait_completion ( server->context, completion,
							   get_uptime_microseconds () + (U64)server->timeout * 1000000 );

	if ( result < 0 )
	{
		destroy_connection ( server );

		return ( check_result ( result, error ) );
	}

	if ( completion->status != 0 )
	{
		result = nterror_to_errno ( (U32)completion->status );

		return ( fail ( error, result > 0 ? result : EIO ) );
	}

	return ( 0 );
}

// --

static void
backend_disconnect ( smba_server_t * base )
{
	struct smb2_mount * server;

	server = (struct smb2_mount *)base;

	if ( server->context )
	{
		smb2_disconnect_share ( server->context );

		destroy_connection ( server );
	}

	free ( server );
}

// --

static S32
backend_open ( smba_server_t * base, CONST_STR name, S32 writable, S32 truncate,
			   smba_file_t ** entry, S32 * error )
{
	struct smb2_mount * server;
	struct smb2_file * file;
	struct smb2_stat_64 st;

	S32 result;

	server = (struct smb2_mount *)base;
	*entry = NULL;

	if ( ! server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	file = calloc ( 1, sizeof ( *file ) );

	if ( ! file )
	{
		return ( fail ( error, ENOMEM ) );
	}

	file->path = encode_path ( name );

	if ( ! file->path )
	{
		free ( file );

		return ( fail ( error, ENOMEM ) );
	}

	result = smb2_stat ( server->context, file->path, &st );

	if ( result < 0 )
	{
		free ( file->path );
		free ( file );

		return ( check_result ( result, error ) );
	}

	file->directory = st.smb2_type == SMB2_TYPE_DIRECTORY;
	file->writable = writable;

	if ( truncate && ! file->directory )
	{
		file->handle = smb2_open ( server->context, file->path, O_RDWR | O_TRUNC );

		if ( ! file->handle )
		{
			free ( file->path );
			free ( file );

			return ( fail ( error, context_error ( server->context ) ) );
		}
	}

	file->server = server;
	file->backend.operations = &smb2_operations;
	file->next = server->files;
	server->files = file;
	*entry = &file->backend;

	return ( 0 );
}

// --

static void
backend_close ( smba_server_t * base, smba_file_t * entry )
{
	struct smb2_mount * server;
	struct smb2_file * file;
	struct smb2_file ** link;

	server = (struct smb2_mount *)base;
	file = (struct smb2_file *)entry;

	for ( link = &server->files; *link != file; link = &( *link )->next )
	{
	}

	*link = file->next;

	if ( server->context )
	{
		if ( file->entries )
		{
			smb2_closedir ( server->context, file->entries );
		}

		if ( file->handle )
		{
			smb2_close ( server->context, file->handle );
		}
	}

	free ( file->path );
	free ( file );
}

// --

static S32
open_handle ( struct smb2_file * file, BOOL writable, S32 * error )
{
	struct smb2_context * context;

	context = file->server->context;

	if ( ! context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	if ( file->handle && ( ! writable || file->writable ) )
	{
		return ( 0 );
	}

	if ( file->handle )
	{
		smb2_close ( context, file->handle );
		file->handle = NULL;
	}

	file->writable = writable || file->writable;
	file->handle = smb2_open ( context, file->path,
							  ( file->writable ? O_RDWR : O_RDONLY ) | ( file->directory ? SMB2_O_DIRECTORY : 0 ) );

	if ( ! file->handle )
	{
		return ( fail ( error, context_error ( context ) ) );
	}

	return ( 0 );
}

// --

static U64
quad_offset ( const QUAD * value )
{
	return ( ( (U64)value->High << 32 ) | value->Low );
}

// --

static S32
transfer ( struct smb2_file * file, U8 * input, const U8 * output, S32 length, const QUAD * offset, S32 * error )
{
	struct smb2_context * context;
	U64 position;
	U32 limit;
	S32 count;
	S32 done;
	S32 n;

	if ( length <= 0 )
	{
		return ( length == 0 ? 0 : fail ( error, EINVAL ) );
	}

	if ( open_handle ( file, output != NULL, error ) < 0 )
	{
		return ( -1 );
	}

	context = file->server->context;
	position = quad_offset ( offset );
	limit = output ? smb2_get_max_write_size ( context ) : smb2_get_max_read_size ( context );
	done = 0;

	if ( ! limit || position > UINT64_MAX - (U64)length )
	{
		return ( fail ( error, EIO ) );
	}

	while ( done < length )
	{
		count = min ( (U32)( length - done ), limit );

		if ( output )
		{
			n = smb2_pwrite ( context, file->handle, output + done, count, position + done );
		}
		else
		{
			n = smb2_pread ( context, file->handle, input + done, count, position + done );
		}

		if ( n < 0 )
		{
			return ( done > 0 ? done : check_result ( n, error ) );
		}

		if ( n == 0 || n > count )
		{
			return ( ( output && done == 0 ) || n > count ? fail ( error, EIO ) : done );
		}

		done += n;
	}

	return ( done );
}

// --

static S32
backend_read ( smba_file_t * file, U8 * data, S32 length, const QUAD * offset, S32 * error )
{
	return ( transfer ( (struct smb2_file *)file, data, NULL, length, offset, error ) );
}

// --

static S32
backend_write ( smba_file_t * file, const U8 * data, S32 length, const QUAD * offset, S32 * error )
{
	return ( transfer ( (struct smb2_file *)file, NULL, data, length, offset, error ) );
}

// --

static S32
backend_lockrec ( smba_file_t * entry, S64 offset, S64 length, S32 shared, S32 unlocked, S32 timeout, S32 * error )
{
	struct smb2_file * file;
	struct smb2_completion completion;
	struct smb2_lock_request req;
	struct smb2_lock_element lock;
	struct smb2_pdu * pdu;
	U64 deadline;
	S32 result;

	file = (struct smb2_file *)entry;

	if ( ( offset < 0 ) || ( length <= 0 ) )
	{
		return ( fail ( error, EINVAL ) );
	}

	if ( open_handle ( file, unlocked == 0 && ! shared, error ) < 0 )
	{
		return ( -1 );
	}

	memset ( &req, 0, sizeof ( req ) );

	lock.offset = offset;
	lock.length = length;
	lock.reserved = 0;
	lock.flags = unlocked ? LOCK_RELEASE : ( ( shared ? LOCK_SHARED : LOCK_EXCLUSIVE ) | LOCK_IMMEDIATE );
	req.lock_count = 1;
	req.locks = &lock;

	memcpy ( req.file_id, *smb2_get_file_id ( file->handle ), sizeof ( req.file_id ) );

	deadline = timeout < 0 ? UINT64_MAX : get_uptime_microseconds () + (U64)timeout * 1000;

	for ( ;; )
	{
		memset ( &completion, 0, sizeof ( completion ) );

		pdu = smb2_cmd_lock_async ( file->server->context, &req, complete_raw, &completion );

		result = wait_raw ( file->server, pdu, &completion, error );

		if ( ( result >= 0 ) || ( unlocked ) || ( ( *error != EACCES ) && ( *error != EAGAIN ) && ( *error != EDEADLK ) ) )
		{
			return ( result );
		}

		if ( get_uptime_microseconds () >= deadline )
		{
			return ( fail ( error, EAGAIN ) );
		}

		Delay ( TICKS_PER_SECOND / 10 );
	}
}

// --

static void
copy_stat ( smba_stat_t * data, const struct smb2_stat_64 * st )
{
	data->is_dir = st->smb2_type == SMB2_TYPE_DIRECTORY;
	data->is_read_only = ( st->smb2_attributes & SMB2_FILE_ATTRIBUTE_READONLY ) != 0;
	data->is_hidden = ( st->smb2_attributes & SMB2_FILE_ATTRIBUTE_HIDDEN ) != 0;
	data->is_system = ( st->smb2_attributes & SMB2_FILE_ATTRIBUTE_SYSTEM ) != 0;
	data->was_changed_since_last_archive = ( st->smb2_attributes & SMB2_FILE_ATTRIBUTE_ARCHIVE ) != 0;
	data->size_low = (U32)st->smb2_size;
	data->size_high = st->smb2_size >> 32;
	data->atime = st->smb2_atime;
	data->mtime = st->smb2_mtime;
	data->ctime = st->smb2_btime;
}

// --

static S32
backend_getattr ( smba_file_t * entry, smba_stat_t * data, S32 * error )
{
	struct smb2_file * file;
	struct smb2_stat_64 st;
	S32 result;

	file = (struct smb2_file *)entry;

	if ( ! file->server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	result = file->handle ? smb2_fstat ( file->server->context, file->handle, &st )
						  : smb2_stat ( file->server->context, file->path, &st );

	if ( result < 0 )
	{
		return ( check_result ( result, error ) );
	}

	copy_stat ( data, &st );

	return ( 0 );
}

// --

static S32
backend_setattr ( smba_file_t * entry, const smba_stat_t * data, const QUAD * size, S32 * error )
{
	struct smb2_file * file;
	struct smb2_completion completion;
	struct smb2_set_info_request req;
	struct smb2_file_basic_info info;
	struct smb2_pdu * pdu;
	S32 result;

	file = (struct smb2_file *)entry;

	if ( open_handle ( file, TRUE, error ) < 0 )
	{
		return ( -1 );
	}

	if ( size )
	{
		result = smb2_ftruncate ( file->server->context, file->handle, quad_offset ( size ) );

		if ( result < 0 )
		{
			return ( check_result ( result, error ) );
		}
	}

	if ( ! data )
	{
		return ( 0 );
	}

	memset ( &info, 0, sizeof ( info ) );
	memset ( &req, 0, sizeof ( req ) );
	memset ( &completion, 0, sizeof ( completion ) );

	info.creation_time.tv_sec = data->ctime > 0 ? data->ctime : 0;
	info.last_access_time.tv_sec = data->atime > 0 ? data->atime : 0;
	info.last_write_time.tv_sec = data->mtime > 0 ? data->mtime : 0;
	info.file_attributes = ( data->is_read_only ? SMB2_FILE_ATTRIBUTE_READONLY : 0 )
						 | ( data->is_hidden ? SMB2_FILE_ATTRIBUTE_HIDDEN : 0 )
						 | ( data->is_system ? SMB2_FILE_ATTRIBUTE_SYSTEM : 0 )
						 | ( data->was_changed_since_last_archive ? SMB2_FILE_ATTRIBUTE_ARCHIVE : 0 );

	if ( ! info.file_attributes )
	{
		info.file_attributes = SMB2_FILE_ATTRIBUTE_NORMAL;
	}

	req.info_type = SMB2_0_INFO_FILE;
	req.file_info_class = SMB2_FILE_BASIC_INFORMATION;
	req.input_data = &info;

	memcpy ( req.file_id, *smb2_get_file_id ( file->handle ), sizeof ( req.file_id ) );

	pdu = smb2_cmd_set_info_async ( file->server->context, &req, complete_raw, &completion );

	return ( wait_raw ( file->server, pdu, &completion, error ) );
}

// --

static struct smb2dirent *
next_directory_entry ( struct smb2_context * context, struct smb2dir * directory, STR name, size_t capacity )
{
	struct smb2dirent * item;

	while ( ( item = smb2_readdir ( context, directory ) ) != NULL )
	{
		if ( strcmp ( item->name, "." ) != 0 && strcmp ( item->name, ".." ) != 0
			 && decode_name ( item->name, name, capacity ) )
		{
			break;
		}
	}

	return ( item );
}

// --

static S32
backend_readdir ( smba_file_t * entry, S32 offset, S32 restart, PTR data, smba_callback_t callback,
				  S32 * eof, S32 * error )
{
	struct smb2_file * file;
	struct smb2_context * context;
	struct smb2dirent * item;
	smba_stat_t metadata;
	char name[256];

	file = (struct smb2_file *)entry;
	context = file->server->context;
	if ( eof )
	{
		*eof = FALSE;
	}

	if ( restart )
	{
		offset = 0;
	}

	if ( ! context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	if ( restart && file->entries )
	{
		smb2_closedir ( context, file->entries );
		file->entries = NULL;
	}

	if ( ! file->entries )
	{
		file->entries = smb2_opendir ( context, file->path );
		file->position = 0;

		if ( ! file->entries )
		{
			return ( fail ( error, context_error ( context ) ) );
		}

		file->next_entry = next_directory_entry ( context, file->entries, name, sizeof ( name ) );
	}

	if ( offset < file->position )
	{
		smb2_rewinddir ( context, file->entries );

		file->position = 0;
		file->next_entry = next_directory_entry ( context, file->entries, name, sizeof ( name ) );
	}

	while ( ( item = file->next_entry ) != NULL )
	{
		S32 position;
		BOOL last;

		if ( file->position == INT32_MAX )
		{
			return ( fail ( error, EOVERFLOW ) );
		}

		position = file->position++;
		file->next_entry = next_directory_entry ( context, file->entries, name, sizeof ( name ) );

		if ( position < offset )
		{
			continue;
		}

		last = file->next_entry == NULL;

		decode_name ( item->name, name, sizeof ( name ) );

		copy_stat ( &metadata, &item->st );

		if ( callback ( data, position, position + 1, name, last, &metadata ) )
		{
			if ( eof )
			{
				*eof = last;
			}

			return ( 0 );
		}
	}

	if ( eof )
	{
		*eof = TRUE;
	}

	return ( 0 );
}

// --

static STR
child_path ( const struct smb2_file * dir, CONST_STR name )
{
	STR child;
	STR path;
	size_t directory_length;
	size_t capacity;

	child = encode_path ( name );

	if ( ! child )
	{
		return ( NULL );
	}

	directory_length = strlen ( dir->path );
	capacity = directory_length + strlen ( child ) + 2;
	path = malloc ( capacity );

	if ( path )
	{
		snprintf ( path, capacity, "%s%s%s", dir->path, directory_length ? "/" : "", child );
	}

	free ( child );

	return ( path );
}

// --

static S32
backend_create ( smba_file_t * entry, CONST_STR name, S32 truncate, S32 * error )
{
	struct smb2_file * dir;
	struct smb2fh * handle;
	STR path;

	dir = (struct smb2_file *)entry;

	if ( ! dir->server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	path = child_path ( dir, name );

	if ( ! path )
	{
		return ( fail ( error, ENOMEM ) );
	}

	handle = smb2_open ( dir->server->context, path, O_RDWR | O_CREAT | ( truncate ? O_TRUNC : 0 ) );

	free ( path );

	if ( ! handle )
	{
		return ( fail ( error, context_error ( dir->server->context ) ) );
	}

	return ( check_result ( smb2_close ( dir->server->context, handle ), error ) );
}

// --

static S32
backend_mkdir ( smba_file_t * entry, CONST_STR name, S32 * error )
{
	struct smb2_file * dir;
	STR path;
	S32 result;

	dir = (struct smb2_file *)entry;

	if ( ! dir->server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	path = child_path ( dir, name );

	if ( ! path )
	{
		return ( fail ( error, ENOMEM ) );
	}

	result = smb2_mkdir ( dir->server->context, path );

	free ( path );

	return ( check_result ( result, error ) );
}

// --

static S32
remove_path ( smba_server_t * base, CONST_STR name, BOOL directory, S32 * error )
{
	struct smb2_mount * server;
	STR path;
	S32 result;

	server = (struct smb2_mount *)base;

	if ( ! server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	path = encode_path ( name );

	if ( ! path )
	{
		return ( fail ( error, ENOMEM ) );
	}

	result = directory ? smb2_rmdir ( server->context, path ) : smb2_unlink ( server->context, path );

	free ( path );

	return ( check_result ( result, error ) );
}

// --

static S32
backend_remove ( smba_server_t * server, CONST_STR path, S32 * error )
{
	return ( remove_path ( server, path, FALSE, error ) );
}

// --

static S32
backend_rmdir ( smba_server_t * server, CONST_STR path, S32 * error )
{
	return ( remove_path ( server, path, TRUE, error ) );
}

// --

static S32
backend_rename ( smba_server_t * base, CONST_STR from, CONST_STR to, S32 * error )
{
	struct smb2_mount * server;
	STR source;
	STR destination;
	S32 result;

	server = (struct smb2_mount *)base;

	if ( ! server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	source = encode_path ( from );
	destination = encode_path ( to );

	if ( source && destination )
	{
		result = smb2_rename ( server->context, source, destination );
	}
	else
	{
		result = -ENOMEM;
	}

	free ( source );
	free ( destination );

	return ( check_result ( result, error ) );
}

// --

static S32
blocks_512 ( U64 blocks, U32 unit )
{
	if ( blocks > (U64)INT32_MAX * 512 / unit )
	{
		return ( INT32_MAX );
	}

	return ( blocks * unit / 512 );
}

// --

static S32
backend_statfs ( smba_server_t * base, S32 * blocks, S32 * used, S32 * error )
{
	struct smb2_mount * server;
	struct smb2_statvfs st;
	U32 unit;
	S32 result;

	server = (struct smb2_mount *)base;

	if ( ! server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	result = smb2_statvfs ( server->context, "", &st );

	if ( result < 0 )
	{
		return ( check_result ( result, error ) );
	}

	unit = st.f_frsize ? st.f_frsize : st.f_bsize;
	unit = unit ? unit : 512;
	*blocks = blocks_512 ( st.f_blocks, unit );
	*used = blocks_512 ( st.f_blocks - min ( st.f_blocks, st.f_bfree ), unit );

	return ( 0 );
}

// --

static S32
backend_uses_unicode ( const smba_server_t * server )
{
	(void)server;

	return ( TRUE );
}

// --

static S32
backend_is_directory ( const smba_file_t * file )
{
	return ( ( (const struct smb2_file *)file )->directory );
}

// --

static S32
backend_flush ( smba_server_t * base, S32 * error )
{
	struct smb2_mount * server;
	struct smb2_file * file;
	S32 result;

	server = (struct smb2_mount *)base;

	if ( ! server->context )
	{
		return ( fail ( error, ENOTCONN ) );
	}

	for ( file = server->files; file; file = file->next )
	{
		if ( file->handle && file->writable )
		{
			result = smb2_fsync ( server->context, file->handle );

			if ( result < 0 )
			{
				return ( check_result ( result, error ) );
			}
		}
	}

	return ( 0 );
}

// --

static S32
backend_wait_for_server ( smba_server_t * server, ULONG * signals )
{
	(void)server;
	(void)signals;

	return ( FALSE );
}

// --

static S32
backend_error_to_errno ( const smba_server_t * server, S32 error )
{
	(void)server;

	return ( error );
}

// --

static S32
backend_get_dircache_size ( smba_server_t * server )
{
	(void)server;

	return ( 0 );
}

// --

static S32
backend_change_dircache_size ( smba_server_t * server, S32 size )
{
	(void)server;
	(void)size;

	return ( -1 );
}

static const struct smba_operations smb2_operations =
{
	.disconnect = backend_disconnect,
	.open = backend_open,
	.close = backend_close,
	.read = backend_read,
	.write = backend_write,
	.lockrec = backend_lockrec,
	.getattr = backend_getattr,
	.setattr = backend_setattr,
	.readdir = backend_readdir,
	.create = backend_create,
	.mkdir = backend_mkdir,
	.remove = backend_remove,
	.rmdir = backend_rmdir,
	.rename = backend_rename,
	.statfs = backend_statfs,
	.uses_unicode = backend_uses_unicode,
	.is_directory = backend_is_directory,
	.flush = backend_flush,
	.wait_for_server = backend_wait_for_server,
	.error_to_errno = backend_error_to_errno,
	.get_dircache_size = backend_get_dircache_size,
	.change_dircache_size = backend_change_dircache_size,
};

// --

static S32
connect_share ( struct smb2_mount * server, CONST_STR host, CONST_STR share, CONST_STR domain,
				CONST_STR user, CONST_STR password, CONST_STR workstation )
{
	struct smb2_completion completion;
	U64 deadline;
	U64 now;
	S32 result;

	now = get_uptime_microseconds ();
	deadline = now + (U64)SMB_STARTUP_RETRY_SECONDS * 1000000;

	for ( ;; )
	{
		if ( SetSignal ( 0, 0 ) & SIGBREAKF_CTRL_C )
		{
			return ( -EINTR );
		}

		server->context = smb2_init_context ();

		if ( ! server->context )
		{
			return ( -ENOMEM );
		}

		smb2_set_version ( server->context, SMB2_VERSION_ANY2 );
		smb2_set_authentication ( server->context, SMB2_SEC_NTLMSSP );
		smb2_set_security_mode ( server->context, SMB2_NEGOTIATE_SIGNING_ENABLED );
		smb2_set_timeout ( server->context, server->timeout );
		smb2_set_password ( server->context, password ? password : "" );

		if ( domain )
		{
			smb2_set_domain ( server->context, domain );
		}

		if ( workstation )
		{
			smb2_set_workstation ( server->context, workstation );
		}

		memset ( &completion, 0, sizeof ( completion ) );

		result = smb2_connect_share_async ( server->context, host, share, user, complete_raw, &completion );

		if ( result >= 0 )
		{
			result = wait_completion ( server->context, &completion,
										min ( now + (U64)server->timeout * 1000000, deadline ) );

			if ( completion.done )
			{
				result = completion.status;
			}
			else
			{
				/* The asynchronous request still holds the stack callback data. */
				destroy_connection ( server );
			}
		}

		if ( result != -ETIMEDOUT && result != -EWOULDBLOCK )
		{
			return ( result );
		}

		if ( server->context )
		{
			destroy_connection ( server );
		}

		if ( get_uptime_microseconds () + 200000 >= deadline )
		{
			return ( result );
		}

		Delay ( TICKS_PER_SECOND / 5 );

		now = get_uptime_microseconds ();
	}
}

// --

enum smba_smb2_start_result
smba_start_smb2 ( CONST_STR service, CONST_STR domain, CONST_STR user, CONST_STR password,
				 CONST_STR workstation, S32 timeout, BOOL allow_fallback,
				 smba_connect_parameters_t * parameters, smba_server_t ** base )
{
	struct smb2_mount * server;
	enum smba_smb2_start_result outcome;
	CONST_STR slash;
	char host[sizeof ( parameters->server_ipname )];
	size_t length;
	S32 result;
	U32 status;

	*base = NULL;

	slash = strncmp ( service, "//", 2 ) == 0 ? strchr ( service + 2, '/' ) : NULL;

	if ( ! slash || slash == service + 2 || ! slash[1] || strchr ( slash + 1, '/' ) )
	{
		report_error ( "SMB2 service must be //server/share." );

		return ( SMBA_SMB2_FAILED );
	}

	length = slash - ( service + 2 );

	if ( length >= sizeof ( host ) || strlen ( slash + 1 ) >= sizeof ( parameters->service ) )
	{
		report_error ( "SMB2 server or share name is too long." );

		return ( SMBA_SMB2_FAILED );
	}

	memcpy ( host, service + 2, length );
	host[length] = '\0';

	server = calloc ( 1, sizeof ( *server ) );

	if ( ! server )
	{
		report_error ( "Not enough memory to start SMB2." );

		return ( SMBA_SMB2_FAILED );
	}

	server->timeout = timeout > 0 ? timeout : 5;

	result = connect_share ( server, host, slash + 1, domain, user, password, workstation );

	if ( result < 0 )
	{
		outcome = SMBA_SMB2_FAILED;

		status = server->context ? (U32)smb2_get_nterror ( server->context ) : 0;

		/* A negotiated dialect makes later failures ineligible for fallback. */
		if ( ( allow_fallback ) && ( server->context ) && ( smb2_get_dialect ( server->context ) == 0 )
		  && ( ( status == SMB2_STATUS_NOT_SUPPORTED ) || ( status == SMB2_STATUS_REVISION_MISMATCH ) ) )
		{
			outcome = SMBA_SMB2_UNSUPPORTED;
		}
		else if ( ( result == -ETIMEDOUT ) || ( result == -EWOULDBLOCK ) )
		{
			report_error ( "Connection to server '%s' timed out after %ld seconds.", host, SMB_STARTUP_RETRY_SECONDS );
		}
		else
		{
			report_error ( "Could not mount SMB2 share '%s' (%s).", service,
						   server->context ? smb2_get_error ( server->context ) : posix_strerror ( -result ) );
		}

		if ( server->context )
		{
			destroy_connection ( server );
		}

		free ( server );

		return ( outcome );
	}

	strcpy ( parameters->server_ipname, host );
	strcpy ( parameters->service, slash + 1 );
	server->backend.operations = &smb2_operations;
	*base = &server->backend;

	return ( SMBA_SMB2_CONNECTED );
}
