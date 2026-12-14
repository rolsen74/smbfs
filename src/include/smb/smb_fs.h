
/*
** SMBFS for AmigaOS.
** Amiga port by Olaf Barthel and contributors.
** Inherited from Sharity-Light.
**
** SPDX-License-Identifier: GPL-2.0-only
*/

// --

/*
 * :ts=4
 *
 * smb_fs.h
 *
 * Copyright (C) 1995 by Paal-Kr. Engstad and Volker Lendecke
 * Modified for use with AmigaOS by Olaf Barthel <obarthel -at- gmx -dot- net>
 * Modified for supporting SMBlockingX packets by Peter Riede <Noster-Riede -at- T-Online -dot- de>
 */

#ifndef _SMB_FS_H_SMB_H
#define _SMB_FS_H_SMB_H

#include "smbfs_types.h"

#ifndef _SMB_H
#include <smb/smb.h>
#endif /* _SMB_H */

#ifndef _SMB_MOUNT_H
#include <smb/smb_mount.h>
#endif /* _SMB_MOUNT_H */

#ifndef _SMB_FS_SB
#include <smb/smb_fs_sb.h>
#endif /* _SMB_FS_SB */

#ifndef _SMB_ABSTRACTION_H
#include "smb_abstraction.h"
#endif /* _SMB_ABSTRACTION_H */

#include <netinet/in.h>

#ifndef _QUAD_MATH_H
#include "quad_math.h"
#endif /* _QUAD_MATH_H */

/* This structure is used to pass the arguments to smb_proc_lockingX */
struct smb_lkrng
{
	off_t	offset;		/* offset to first byte to be (un)locked */
	S32 	len;		/* bytesize of the block */
};

/* Macros to get at offsets within smb_lkrng and smb_unlkrng
   structures. We cannot define these as actual structures
   due to possible differences in structure packing
   on different machines/compilers. */

#define SMB_LPID_OFFSET(indx)				(10 * (indx))
#define SMB_LKOFF_OFFSET(indx)				( 2 + (10 * (indx)))
#define SMB_LKLEN_OFFSET(indx)				( 6 + (10 * (indx)))
#define SMB_LARGE_LKOFF_OFFSET_HIGH(indx)	(4 + (20 * (indx)))
#define SMB_LARGE_LKOFF_OFFSET_LOW(indx)	(8 + (20 * (indx)))
#define SMB_LARGE_LKLEN_OFFSET_HIGH(indx)	(12 + (20 * (indx)))
#define SMB_LARGE_LKLEN_OFFSET_LOW(indx)	(16 + (20 * (indx)))

/*****************************************************************************/

/* proc.c */
void smb_translate_error_class_and_code(S32 errcls,S32 error,STR * class_ptr,STR * code_ptr);
S32 smb_errno(S32 errcls, S32 error);
S32 smb_payload_size(const struct smb_server *server, S32 wct, S32 bcc);
S32 smb_proc_open(struct smb_server *server, CONST_STR pathname, S32 len, S32 writable, S32 truncate, struct smb_dirent *entry, S32 * error_ptr);
S32 smb_proc_close(struct smb_server *server, U16 fileid, U32 mtime, S32 * error_ptr);
S32 smb_proc_read(struct smb_server *server, struct smb_dirent *finfo, off_t offset, S32 count, U8 *data, S32 * error_ptr);
S32 smb_proc_write (struct smb_server *server, struct smb_dirent *finfo, off_t offset, S32 count, const U8 *data, S32 * error_ptr);
S32 smb_proc_writex (struct smb_server *server, struct smb_dirent *finfo, const QUAD * const offset, S32 count, const U8 *data, S32 * error_ptr);
S32 smb_proc_readx (struct smb_server *server, struct smb_dirent *finfo, const QUAD * const offset, S32 count, U8 *data, S32 * error_ptr);
S32 smb_proc_lockingX (struct smb_server *server, struct smb_dirent *finfo, const struct smb_lkrng *locks, S32 num_entries, S32 mode, S32 timeout, S32 * error_ptr);
S32 smb_proc_create(struct smb_server *server, CONST_STR path, S32 len, struct smb_dirent *entry, S32 * error_ptr);
S32 smb_proc_mv(struct smb_server *server, CONST_STR opath, const S32 olen, CONST_STR npath, const S32 nlen, S32 * error_ptr);
S32 smb_proc_mkdir(struct smb_server *server, CONST_STR path, const S32 len, S32 * error_ptr);
S32 smb_proc_rmdir(struct smb_server *server, CONST_STR path, const S32 len, S32 * error_ptr);
S32 smb_proc_unlink(struct smb_server *server, CONST_STR path, const S32 len, S32 * error_ptr);
S32 smb_proc_trunc(struct smb_server *server, struct smb_dirent *entry, U32 length, S32 * error_ptr);
S32 smb_proc_readdir(struct smb_server *server, CONST_STR path, dircache_t * dircache, S32 * end_of_search_ptr, S32 * error_ptr);
S32 smb_proc_getattr_core(struct smb_server *server, CONST_STR path, S32 len, struct smb_dirent *entry, S32 * error_ptr);
S32 smb_proc_getattrE(struct smb_server *server, struct smb_dirent *entry, S32 * error_ptr);
S32 smb_query_path_information(struct smb_server *server, CONST_STR path, S32 len, S32 fid, struct smb_dirent *entry, S32 * error_ptr);
S32 smb_set_file_information(struct smb_server *server, struct smb_dirent *entry, const QUAD * const size, S32 * error_ptr);
S32 smb_proc_setattr_core(struct smb_server *server, CONST_STR path, S32 len, const struct smb_dirent *new_finfo, S32 * error_ptr);
S32 smb_proc_setattrE(struct smb_server *server, U16 fid, struct smb_dirent *new_entry, S32 * error_ptr);
S32 smb_proc_dskattr (struct smb_server *server, struct smb_dskattr *attr, S32 * error_ptr);
S32 smb_proc_connect(struct smb_server *server, S32 * error_ptr);
S32 smb_proc_read_raw (struct smb_server *server, struct smb_dirent *finfo, const QUAD * const offset_quad, S32 count, U8 *data, S32 * error_ptr);
S32 smb_proc_write_raw (struct smb_server *server, struct smb_dirent *finfo, const QUAD * const offset_quad, S32 count, const U8 *data, S32 * error_ptr);

/* sock.c */
S32 smb_discard_netbios_frames(struct smb_server *server, S32 sock_fd, S32 * error_ptr);
void smb_check_server_connection(struct smb_server *server, S32 error);
void smb_release(struct smb_server *server);
S32 smb_connect(struct smb_server *server, S32 * error_ptr);
S32 smb_request(struct smb_server *server, S32 command, PTR input_payload,CONST_PTR output_payload,S32 payload_size, S32 * error_ptr);
S32 smb_trans2_request(struct smb_server *server, S32 command, S32 *data_len, S32 *param_len, U8 **data, U8 **param, S32 * error_ptr);
S32 smb_request_read_raw (struct smb_server *server, U8 *target, S32 max_len, S32 * error_ptr);
S32 smb_request_write_raw (struct smb_server *server, const U8 * source, S32 length, S32 * error_ptr);

#endif /* _SMB_FS_H_SMB_H */
