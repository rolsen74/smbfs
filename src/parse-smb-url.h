
/*
** SMBFS for AmigaOS.
** Amiga port by Olaf Barthel and contributors.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

/*
 * :ts=4
 *
 * SMB file system wrapper for AmigaOS, using the AmiTCP V3 API
 *
 * Copyright (C) 2019 by Olaf 'Olsen' Barthel <obarthel -at- gmx -dot- net>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#ifndef _PARSE_SMB_URL_H
#define _PARSE_SMB_URL_H

#include "smbfs_types.h"

/****************************************************************************/

#include <stddef.h>

/****************************************************************************/

/* SMB URI parameters, as processed and produced by parse_smb_url_args(). */
struct smb_url_args
{
	/* Each string pointer is either a NULL pointer (not provided by the
	 * URI text), or it points to a NUL-terminated string.
	 */
	STR domain;
	STR username;
	STR password;
	STR server;
	STR port;
	STR share;
	STR path;
};

/****************************************************************************/

S32 could_be_smb_url(CONST_STR arg);
struct smb_url_args * parse_smb_url_args(CONST_STR arg);
/* Release the returned object and all of its component strings. */
void free_smb_url_args(struct smb_url_args *args);

/****************************************************************************/

#endif /* _PARSE_SMB_URL_H */
