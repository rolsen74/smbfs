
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
 * smb.h
 *
 * Copyright (C) 1995 by Paal-Kr. Engstad and Volker Lendecke
 * Modified for use with AmigaOS by Olaf Barthel <obarthel -at- gmx -dot- net>
 */

#ifndef _SMB_H
#define _SMB_H

#include "smbfs_types.h"

#define SMB_MAXNAMELEN 255


/*
 * Set/Get values in SMB-byte order
 */

#define PVAL(buf,pos)		((U32)BVAL(buf,pos))

#define BVAL(buf,pos)		(((U8 *)(buf))[pos])
#define WVAL(buf,pos)		(((U16)PVAL(buf,pos))|((U16)PVAL(buf,(pos)+1))<<8)
#define DVAL(buf,pos)		(((U32)WVAL(buf,pos))|((U32)WVAL(buf,(pos)+2))<<16)

#define BSET(buf,pos,val)	(BVAL(buf,pos)=((val) & 0xFF))
#define WSET(buf,pos,val)	do { BVAL(buf,pos)=((val) & 0xFF); BVAL(buf,(pos)+1)=(((U32)(val))>>8) & 0xFF; } while (0)
#define DSET(buf,pos,val)	do { WSET(buf,pos,(val)); WSET(buf,(pos)+2,((U32)(val))>>16); } while (0)

#define smb_base(buf)	((U8 *)(((U8 *)(buf))+4))

enum smb_protocol
{
	PROTOCOL_NONE,
	PROTOCOL_CORE,
	PROTOCOL_COREPLUS,
	PROTOCOL_LANMAN1,
	PROTOCOL_LANMAN2,
	PROTOCOL_NT1
};

enum smb_conn_state
{
	CONN_VALID,		/* everything's fine */
	CONN_INVALID,	/* Something went wrong, but did not
					   try to reconnect yet. */
	CONN_RETRIED	/* Tried a reconnection, but was refused */
};

struct smb_dskattr
{
	U64 total;
	U32 allocblocks;
	U32 blocksize;
	U64 free;
};

/*
 * Contains all relevant data on an SMB networked file.
 */
struct smb_dirent
{
	U16			fileid;					/* What id to handle a file with? */
	U32			attr;					/* Attribute fields, DOS value */

	time_t			atime, mtime, 
					wtime, ctime;			/* Times, as seen by the server, normalized
											 * to UTC. The ugly conversion happens in
											 * proc.c
											 */

	U32			size_low;				/* File size (least significant 32 bits). */
	U32			size_high;				/* File size (most significant 32 bits). */

	STR			complete_path;			/* Complete path, MS-DOS notation, with '\' */
	size_t			complete_path_size;		/* Number of bytes allocated for name; this is
											 * used only by the directory reader and
											 * the cache.
											 */

	S32				len;					/* Name length. */

	U32		opened:1;				/* is it open on the fileserver? */
	U32		writable:1;				/* was opened for read/write access? */
};

#endif /* _SMB_H */
