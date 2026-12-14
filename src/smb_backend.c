
/*
** Original smbfs by Olaf Barthel and contributors.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

#include "smbfs.h"
#include "smb_backend.h"

// --

void
smba_disconnect ( smba_server_t *server )
{
	server->operations->disconnect ( server );
}

// --

S32
smba_open ( smba_server_t *s, CONST_STR name, S32 writable, S32 truncate_file, smba_file_t **file, S32 *error_ptr )
{
	return ( s->operations->open ( s, name, writable, truncate_file, file, error_ptr ) );
}

// --

void
smba_close ( smba_server_t *s, smba_file_t *f )
{
	s->operations->close ( s, f );
}

// --

S32
smba_read ( smba_file_t *f, U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr )
{
	return ( f->operations->read ( f, data, len, offset, error_ptr ) );
}

// --

S32
smba_write ( smba_file_t *f, const U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr )
{
	return ( f->operations->write ( f, data, len, offset, error_ptr ) );
}

// --

S32
smba_lockrec ( smba_file_t *f, S64 offset, S64 len, S32 mode, S32 unlocked, S32 timeout, S32 *error_ptr )
{
	return ( f->operations->lockrec ( f, offset, len, mode, unlocked, timeout, error_ptr ) );
}

// --

S32
smba_getattr ( smba_file_t *f, smba_stat_t *data, S32 *error_ptr )
{
	return ( f->operations->getattr ( f, data, error_ptr ) );
}

// --

S32
smba_setattr ( smba_file_t *f, const smba_stat_t *data, const QUAD *const size, S32 *error_ptr )
{
	return ( f->operations->setattr ( f, data, size, error_ptr ) );
}

// --

S32
smba_readdir ( smba_file_t *f, S32 offs, S32 restart, PTR callback_data, smba_callback_t callback, S32 *eof_ptr, S32 *error_ptr )
{
	return ( f->operations->readdir ( f, offs, restart, callback_data, callback, eof_ptr, error_ptr ) );
}

// --

S32
smba_create ( smba_file_t *dir, CONST_STR name, S32 truncate, S32 *error_ptr )
{
	return ( dir->operations->create ( dir, name, truncate, error_ptr ) );
}

// --

S32
smba_mkdir ( smba_file_t *dir, CONST_STR name, S32 *error_ptr )
{
	return ( dir->operations->mkdir ( dir, name, error_ptr ) );
}

// --

S32
smba_remove ( smba_server_t *s, CONST_STR path, S32 *error_ptr )
{
	return ( s->operations->remove ( s, path, error_ptr ) );
}

// --

S32
smba_rmdir ( smba_server_t *s, CONST_STR path, S32 *error_ptr )
{
	return ( s->operations->rmdir ( s, path, error_ptr ) );
}

// --

S32
smba_rename ( smba_server_t *s, CONST_STR from, CONST_STR to, S32 *error_ptr )
{
	return ( s->operations->rename ( s, from, to, error_ptr ) );
}

// --

S32
smba_statfs ( smba_server_t *s, S32 *blocks, S32 *used, S32 *error_ptr )
{
	return ( s->operations->statfs ( s, blocks, used, error_ptr ) );
}

// --

S32
smba_uses_unicode ( const smba_server_t *server )
{
	return ( server->operations->uses_unicode ( server ) );
}

// --

S32
smba_is_directory ( const smba_file_t *file )
{
	return ( file->operations->is_directory ( file ) );
}

// --

S32
smba_flush ( smba_server_t *server, S32 *error_ptr )
{
	return ( server->operations->flush ( server, error_ptr ) );
}

// --

S32
smba_wait_for_server ( smba_server_t *server, ULONG *signals )
{
	return ( server->operations->wait_for_server ( server, signals ) );
}

// --

S32
smba_error_to_errno ( const smba_server_t *server, S32 error )
{
	return ( server ? server->operations->error_to_errno ( server, error ) : error );
}

// --

S32
smba_get_dircache_size ( smba_server_t *server )
{
	return ( server->operations->get_dircache_size ( server ) );
}

// --

S32
smba_change_dircache_size ( smba_server_t *server, S32 cache_size )
{
	return ( server->operations->change_dircache_size ( server, cache_size ) );
}
