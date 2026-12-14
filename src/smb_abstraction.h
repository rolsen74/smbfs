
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
 * Name: smb_abstraction.h
 * Description: Interface to the smb abstraction layer.
 * Author: Christian Starkjohann <cs -at- hal -dot- kph -dot- tuwien -dot- ac -dot- at>
 * Date: 1996-12-31
 * Copyright: GNU-GPL
 *
 * Modified for use with AmigaOS by Olaf Barthel <obarthel -at- gmx -dot- net>
 * Modified to support record locking by Peter Riede <Noster-Riede -at- T-Online -dot- de>
 */

#ifndef _SMB_ABSTRACTION_H
#define _SMB_ABSTRACTION_H 1

#include "smbfs_types.h"

/****************************************************************************/

#include <time.h>

/****************************************************************************/

#include "quad_math.h"
#include <exec/types.h>

/* Access and truncation flags for smba_open(). */
#define open_read_only		FALSE
#define open_writable		TRUE

#define open_dont_truncate	FALSE
#define open_truncate		TRUE

/****************************************************************************/

typedef struct smba_connect_parameters
{
	char	server_ipname[64];
	char	service[64];
	/* Returned pointers borrow storage from the connected server. */
	STR	server_name;
	STR	client_name;
	STR	username;
	STR	password;
} smba_connect_parameters_t;

typedef struct smba_stat
{
	U32		is_dir:1;
	U32		is_read_only:1;
	U32		is_hidden:1;
	U32		is_system:1;
	U32		was_changed_since_last_archive:1;

	U32	size_low;
	U32	size_high;

	time_t			atime;
	time_t			ctime;
	time_t			mtime;
} smba_stat_t;

/*****************************************************************************/

/* File and server handles are owned by the active protocol backend. */
typedef struct smba_server smba_server_t;
typedef struct smba_file smba_file_t;

typedef S32 (*smba_callback_t) (PTR callback_data, S32 fpos, S32 nextpos, CONST_STR name, S32 eof, const smba_stat_t * st);

/****************************************************************************/

void smba_disconnect(smba_server_t *server);
S32 smba_open(smba_server_t *s, CONST_STR name, S32 writable, S32 truncate_file, smba_file_t **file, S32 *error_ptr);
void smba_close(smba_server_t *s, smba_file_t *f);
S32 smba_read(smba_file_t *f, U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr);
S32 smba_write(smba_file_t *f, const U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr);
S32 smba_lockrec(smba_file_t *f, S64 offset, S64 len, S32 mode, S32 unlocked, S32 timeout, S32 *error_ptr);
S32 smba_getattr(smba_file_t *f, smba_stat_t *data, S32 *error_ptr);
S32 smba_setattr(smba_file_t *f, const smba_stat_t *data, const QUAD *const size, S32 *error_ptr);
S32 smba_readdir(smba_file_t *f, S32 offs, S32 restart, PTR callback_data, smba_callback_t callback, S32 *eof_ptr, S32 *error_ptr);
S32 smba_create(smba_file_t *dir, CONST_STR name, S32 truncate, S32 *error_ptr);
S32 smba_mkdir(smba_file_t *dir, CONST_STR name, S32 *error_ptr);
S32 smba_remove(smba_server_t *s, CONST_STR path, S32 *error_ptr);
S32 smba_rmdir(smba_server_t *s, CONST_STR path, S32 *error_ptr);
S32 smba_rename(smba_server_t *s, CONST_STR from, CONST_STR to, S32 *error_ptr);
S32 smba_statfs(smba_server_t *s, S32 *blocks, S32 *used, S32 *error_ptr);
S32 smba_start(CONST_STR service, CONST_STR opt_workgroup, CONST_STR opt_username, CONST_STR opt_password, CONST_STR opt_clientname, CONST_STR opt_servername, S32 opt_cachesize, S32 opt_cache_tables, S32 opt_max_transmit, S32 opt_timeout, S32 opt_raw_smb, S32 opt_unicode, S32 opt_prefer_core_protocol, S32 opt_case_sensitive, S32 opt_session_setup_delay_unicode, S32 opt_write_behind, S32 opt_smb_request_write_threshold, S32 opt_smb_request_read_threshold, S32 opt_scatter_gather, S32 opt_tcp_no_delay, S32 opt_socket_receive_buffer_size, S32 opt_socket_send_buffer_size, S32 *error_ptr, smba_connect_parameters_t *smba_connect_par, smba_server_t **smba_server_ptr);
S32 smba_uses_unicode(const smba_server_t *server);
S32 smba_is_directory(const smba_file_t *file);
S32 smba_flush(smba_server_t *server, S32 *error_ptr);
S32 smba_wait_for_server(smba_server_t *server, ULONG *signals);
S32 smba_error_to_errno(const smba_server_t *server, S32 error);
S32 smba_error_to_ioerr(S32 error);
STR smba_error_text(S32 error);
#ifdef SMBFS_HAVE_SMB2
enum smba_smb2_start_result
{
	SMBA_SMB2_FAILED = -1,
	SMBA_SMB2_CONNECTED,
	SMBA_SMB2_UNSUPPORTED
};

enum smba_smb2_start_result smba_start_smb2(CONST_STR service, CONST_STR domain, CONST_STR user,
                    CONST_STR password, CONST_STR workstation, S32 timeout, BOOL allow_fallback,
                    smba_connect_parameters_t *parameters, smba_server_t **server);
#endif
#if defined(DUMP_SMB)
void smba_control_dump(S32 enable, S32 level, CONST_STR file_name);
#endif
S32 smba_get_dircache_size(struct smba_server *server);
S32 smba_change_dircache_size(struct smba_server *server, S32 cache_size);

/****************************************************************************/

#endif /* _SMB_ABSTRACTION_H */
