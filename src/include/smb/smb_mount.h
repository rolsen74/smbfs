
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
 * smb_mount.h
 *
 * Copyright (C) 1995 by Paal-Kr. Engstad and Volker Lendecke
 * Modified for use with AmigaOS by Olaf Barthel <obarthel -at- gmx -dot- net>
 */

#ifndef _SMB_MOUNT_H
#define _SMB_MOUNT_H

#include "smbfs_types.h"

#include <netinet/in.h>

struct smb_mount_data
{
	S32					fd;

	struct sockaddr_in	addr;

	char				workgroup_name[17];
	char				server_name[17];
	char				client_name[17];
	char				service[64];

	char				username[64];
	char				password[64];

	S32					given_max_xmit;
};

#endif
