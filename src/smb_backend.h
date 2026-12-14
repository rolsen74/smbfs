
/*
** Original smbfs by Olaf Barthel and contributors.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

#ifndef SMBFS_BACKEND_H
#define SMBFS_BACKEND_H

#include "smb_abstraction.h"

#define SMB_STARTUP_RETRY_SECONDS 60

struct smba_operations
{
	void (*disconnect)(smba_server_t *server);
	S32 (*open)(smba_server_t *s, CONST_STR name, S32 writable, S32 truncate_file, smba_file_t **file, S32 *error_ptr);
	void (*close)(smba_server_t *s, smba_file_t *f);
	S32 (*read)(smba_file_t *f, U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr);
	S32 (*write)(smba_file_t *f, const U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr);
	S32 (*lockrec)(smba_file_t *f, S64 offset, S64 len, S32 mode, S32 unlocked, S32 timeout, S32 *error_ptr);
	S32 (*getattr)(smba_file_t *f, smba_stat_t *data, S32 *error_ptr);
	S32 (*setattr)(smba_file_t *f, const smba_stat_t *data, const QUAD *const size, S32 *error_ptr);
	S32 (*readdir)(smba_file_t *f, S32 offs, S32 restart, PTR callback_data, smba_callback_t callback, S32 *eof_ptr, S32 *error_ptr);
	S32 (*create)(smba_file_t *dir, CONST_STR name, S32 truncate, S32 *error_ptr);
	S32 (*mkdir)(smba_file_t *dir, CONST_STR name, S32 *error_ptr);
	S32 (*remove)(smba_server_t *s, CONST_STR path, S32 *error_ptr);
	S32 (*rmdir)(smba_server_t *s, CONST_STR path, S32 *error_ptr);
	S32 (*rename)(smba_server_t *s, CONST_STR from, CONST_STR to, S32 *error_ptr);
	S32 (*statfs)(smba_server_t *s, S32 *blocks, S32 *used, S32 *error_ptr);
	S32 (*uses_unicode)(const smba_server_t *server);
	S32 (*is_directory)(const smba_file_t *file);
	S32 (*flush)(smba_server_t *server, S32 *error_ptr);
	S32 (*wait_for_server)(smba_server_t *server, ULONG *signals);
	S32 (*error_to_errno)(const smba_server_t *server, S32 error);
	S32 (*get_dircache_size)(smba_server_t *server);
	S32 (*change_dircache_size)(smba_server_t *server, S32 cache_size);
};

struct smba_server
{
	const struct smba_operations *operations;
};

struct smba_file
{
	const struct smba_operations *operations;
};

#endif
