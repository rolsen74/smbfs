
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

#ifndef SMB1_STATE_H
#define SMB1_STATE_H

#include "smb_backend.h"
#include "smb_fs_sb.h"
#include "splay.h"

#define open_dont_need_fid FALSE
#define open_need_fid TRUE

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

	struct smb1_file *	cache_for;	/* owner of this cache */

	S32					cache_size;	/* number of entries available
									 * for caching
									 */
	struct smb_dirent	cache[];
} dircache_t;

typedef struct smb1_server
{
	smba_server_t backend;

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
} smb1_server_t;

typedef struct smb1_file
{
	struct MinNode			node;
	smba_file_t				backend;

	#ifdef USE_SPLAY_TREE

	struct splay_node		splay_address_node;
	struct splay_node		splay_name_node;

	#endif /* USE_SPLAY_TREE */

	struct smb1_server *	server;

	struct smb_dirent		dirent;
	U32					attr_time;		/* time when dirent was read */
	dircache_t *			dircache;		/* content cache for directories */

	U32				is_valid:1;		/* server was down, entry removed, ... */
	U32				attr_dirty:1;	/* attribute cache is dirty */
} smb1_file_t;

/****************************************************************************/

S32 get_dircache_entries_available(const dircache_t * dircache);
struct smb_dirent * get_next_dircache_entry(dircache_t * dircache);
struct smb_dirent * get_first_dircache_entry(dircache_t * dircache);
void smba_invalidate_all_inodes(smb1_server_t *server);
S32 BroadcastNameQuery(CONST_STR name, CONST_STR scope, U8 *address);
S32 SendNetBIOSStatusQuery(struct sockaddr_in sox, STR server_name, S32 server_name_size, STR workgroup_name, S32 workgroup_name_size);

void smb1_disconnect(smb1_server_t *server);
S32 smb1_open(smb1_server_t *s, CONST_STR name, S32 writable, S32 truncate_file, smb1_file_t **file, S32 *error_ptr);
void smb1_close(smb1_server_t *s, smb1_file_t *f);
S32 smb1_read(smb1_file_t *f, U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr);
S32 smb1_write(smb1_file_t *f, const U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr);
S32 smb1_lockrec(smb1_file_t *f, S64 offset, S64 len, S32 mode, S32 unlocked, S32 timeout, S32 *error_ptr);
S32 smb1_getattr(smb1_file_t *f, smba_stat_t *data, S32 *error_ptr);
S32 smb1_setattr(smb1_file_t *f, const smba_stat_t *data, const QUAD *const size, S32 *error_ptr);
S32 smb1_readdir(smb1_file_t *f, S32 offs, S32 restart, PTR callback_data, smba_callback_t callback, S32 *eof_ptr, S32 *error_ptr);
S32 smb1_create(smb1_file_t *dir, CONST_STR name, S32 truncate, S32 *error_ptr);
S32 smb1_mkdir(smb1_file_t *dir, CONST_STR name, S32 *error_ptr);
S32 smb1_remove(smb1_server_t *s, CONST_STR path, S32 *error_ptr);
S32 smb1_rmdir(smb1_server_t *s, CONST_STR path, S32 *error_ptr);
S32 smb1_rename(smb1_server_t *s, CONST_STR from, CONST_STR to, S32 *error_ptr);
S32 smb1_statfs(smb1_server_t *s, S32 *blocks, S32 *used, S32 *error_ptr);
S32 smb1_uses_unicode(const smb1_server_t *server);
S32 smb1_is_directory(const smb1_file_t *file);
S32 smb1_flush(smb1_server_t *server, S32 *error_ptr);
S32 smb1_wait_for_server(smb1_server_t *server, ULONG *signals);
S32 smb1_error_to_errno(const smb1_server_t *server, S32 error);
S32 smb1_get_dircache_size(smb1_server_t *server);
S32 smb1_change_dircache_size(smb1_server_t *server, S32 cache_size);

extern const struct smba_operations smb1_operations;

#endif
