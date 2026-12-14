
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

#ifndef _QUAD_MATH_H
#include "quad_math.h"
#endif /* _QUAD_MATH_H */

/****************************************************************************/

#ifndef _SPLAY_H
#include "splay.h"
#endif /* _SPLAY_H */

/*****************************************************************************/

#ifndef _SMB_FS_SB
#include <smb/smb_fs_sb.h>
#endif /* _SMB_FS_SB */

#ifndef _SMB_H
#include <smb/smb.h>
#endif /* _SMB_H */

/*****************************************************************************/

/* These should make the respective purpose of each make_open()
 * parameter clearer. The read/write and truncate options are
 * also used by smba_open().
 */
#define open_dont_need_fid	FALSE
#define open_need_fid		TRUE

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

typedef struct dircache
{
	struct MinNode		min_node;

	S32					base;
	S32					cache_used;	/* number of cache entries
									 * currently used
									 */
	S32					eof;		/* cache end is eof */
	S32					is_valid;	/* cache can be used */

	S32					sid;		/* search identifier */
	S32					close_sid;	/* if cache scan is restarted without closing
									 * the directory first, this is the id to use.
									 */
	U32				resume_key;	/* for resuming directory scanning with
									 * TRANS2_FIND_FIRST2/TRANS2_FIND_NEXT2
									 */
	U8					search_resume_key[22];
									/* For resuming directory scanning with
									 * SMB_COM_FIND.
									 */
	S32					num_entries_read;
	S32					cache_base;
									/* Total number of cache entries read
									 * over multiple cache refill operations.
									 */
	U32				created_at;	/* for invalidation */

	struct smba_file *	cache_for;	/* owner of this cache */

	S32					cache_size;	/* number of entries available
									 * for caching
									 */
	struct smb_dirent	cache[];
} dircache_t;

typedef struct smba_server
{
	struct smb_server	server;
	struct MinList		open_files;

	#ifdef USE_SPLAY_TREE

	struct splay_tree	open_file_address_tree;
	struct splay_tree	open_file_name_tree;

	#endif /* USE_SPLAY_TREE */

	U32				num_open_files;

	struct MinList		dircache_list;
	S32					dircache_list_size;

	U32			supports_E:1;
	U32			supports_E_known:1;
} smba_server_t;

typedef struct smba_file
{
	struct MinNode			node;

	#ifdef USE_SPLAY_TREE

	struct splay_node		splay_address_node;
	struct splay_node		splay_name_node;

	#endif /* USE_SPLAY_TREE */

	struct smba_server *	server;

	struct smb_dirent		dirent;
	U32					attr_time;		/* time when dirent was read */
	dircache_t *			dircache;		/* content cache for directories */

	U32				is_valid:1;		/* server was down, entry removed, ... */
	U32				attr_dirty:1;	/* attribute cache is dirty */
} smba_file_t;

/****************************************************************************/

typedef S32 (*smba_callback_t) (PTR callback_data, S32 fpos, S32 nextpos, CONST_STR name, S32 eof, const smba_stat_t * st);

/****************************************************************************/

S32 get_dircache_entries_available(const dircache_t * dircache);
struct smb_dirent * get_next_dircache_entry(dircache_t * dircache);
struct smb_dirent * get_first_dircache_entry(dircache_t * dircache);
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
void smba_invalidate_all_inodes(smba_server_t *server);
S32 smba_start(CONST_STR service, CONST_STR opt_workgroup, CONST_STR opt_username, CONST_STR opt_password, CONST_STR opt_clientname, CONST_STR opt_servername, S32 opt_cachesize, S32 opt_cache_tables, S32 opt_max_transmit, S32 opt_timeout, S32 opt_raw_smb, S32 opt_unicode, S32 opt_prefer_core_protocol, S32 opt_case_sensitive, S32 opt_session_setup_delay_unicode, S32 opt_write_behind, S32 opt_smb_request_write_threshold, S32 opt_smb_request_read_threshold, S32 opt_scatter_gather, S32 opt_tcp_no_delay, S32 opt_socket_receive_buffer_size, S32 opt_socket_send_buffer_size, S32 *error_ptr, S32 *smb_error_class_ptr, S32 *smb_error_ptr, smba_connect_parameters_t *smba_connect_par, smba_server_t **smba_server_ptr);
S32 smba_get_dircache_size(struct smba_server *server);
S32 smba_change_dircache_size(struct smba_server *server, S32 cache_size);

/****************************************************************************/

#endif /* _SMB_ABSTRACTION_H */
