
/*
** SMBFS for AmigaOS.
** Amiga port by Olaf Barthel and contributors.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

/*
 * :ts=4
 *
 * SMB file system wrapper for AmigaOS, using the AmiTCP V3 API
 *
 * Copyright (C) 2000-2019 by Olaf 'Olsen' Barthel <obarthel -at- gmx -dot- net>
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

#ifndef _SMBFS_H
#define _SMBFS_H 1

#include "smbfs_types.h"

/****************************************************************************/

#ifndef _SYSTEM_HEADERS_H
#include "system_headers.h"
#endif /* _SYSTEM_HEADERS_H */

#ifndef _ASSERT_H
#include "assert.h"
#endif /* _ASSERT_H */

#ifndef _QUAD_MATH_H
#include "quad_math.h"
#endif /* _QUAD_MATH_H */

#ifndef _SPLAY_H
#include "splay.h"
#endif /* _SPLAY_H */

/****************************************************************************/

#define SAME (0)
#define OK (0)
#define CANNOT !
#define NOT !
#define NO !
#define NOTHING ((void)0)

/****************************************************************************/

#ifndef ZERO
#define ZERO ((BPTR)NULL)
#endif /* ZERO */

/****************************************************************************/

#ifndef AMIGA_COMPILER_H

/****************************************************************************/

#if defined(__SASC)
#define FAR __far
#define ASM __asm
#define REG(r,p) register __##r p
#define INLINE __inline
#define STDARGS __stdargs
#endif /* __SASC */

#if defined(__GNUC__)
#define FAR
#define ASM
#define REG(r,p) p __asm(#r)
#define INLINE __inline__
#define STDARGS
#endif /* __GNUC__ */

/****************************************************************************/

#ifndef VARARGS68K
#define VARARGS68K
#endif /* VARARGS68K */

/*****************************************************************************/

#endif /* AMIGA_COMPILER_H */

/*****************************************************************************/

/* smbfs file system signature (SMB\0), as suggested by Chris Handley
 * and Chris Young.
 */
#define ID_SMB_DISK 0x534D4200

/*****************************************************************************/

#ifndef min
#define min(a,b) ((a) < (b) ? (a) : (b))
#endif /* min */

#ifndef max
#define max(a,b) ((a) > (b) ? (a) : (b))
#endif /* max */

/****************************************************************************/

#if defined(__SASC)
extern struct Library * FAR AbsExecBase;
#else
#ifndef AbsExecBase
#define AbsExecBase (*(struct Library **)4)
#endif /* AbsExecBase */
#endif /* __SASC */

/****************************************************************************/

extern struct Library * SocketBase;
extern struct Library * SysBase;
extern struct Library * DOSBase;

/****************************************************************************/

#if defined(__amigaos4__)

/****************************************************************************/

extern struct ExecIFace *	IExec;
extern struct DOSIFace *	IDOS;
extern struct SocketIFace *	ISocket;

/****************************************************************************/

#endif /* __amigaos4__ */

/****************************************************************************/

#ifndef h_errno
extern S32 h_errno;
#endif

/****************************************************************************/

extern S32 BroadcastNameQuery(CONST_STR name, CONST_STR scope, U8 *address);
extern S32 SendNetBIOSStatusQuery(struct sockaddr_in sox,STR server_name,S32 server_name_size,STR workgroup_name,S32 workgroup_name_size);
extern S32 compare_names(CONST_STR a,CONST_STR b);
extern S32 get_time_zone_delta(void);
extern STR posix_strerror(S32 error);
extern STR host_strerror(S32 error);
extern U64 get_uptime_microseconds(void);
extern time_t tm_to_seconds(const struct tm * const tm);
extern U32 get_current_time(void);
extern void seconds_to_tm(time_t seconds,struct tm * tm);
extern void VARARGS68K report_error(CONST_STR fmt,...);
extern void string_toupper(STR s);
extern void VARARGS68K LocalSNPrintf(STR buffer, S32 limit, CONST_STR formatString,...);
extern STR escape_name(CONST_STR name);
extern CONST_STR convert_quad_to_string(const QUAD * number);

/****************************************************************************/

size_t strlcpy(STR dst, CONST_STR src, size_t siz);
size_t strlcat(STR dst, CONST_STR src, size_t siz);

/****************************************************************************/

extern void smb_encrypt(const U8 *passwd, const U8 *c8, U8 *p24);
extern void smb_nt_encrypt(const U8 *passwd, const U8 *c8, U8 *p24);

/****************************************************************************/

extern void free_memory(PTR address);
extern PTR allocate_memory(S32 size);
extern PTR allocate_cleared_memory(S32 count, S32 record_size);

#define malloc(s) allocate_memory(s)
#define free(m) free_memory(m)
#define calloc(n, s) allocate_cleared_memory(n, s)

/****************************************************************************/

extern S32 smbfs_strncasecmp(CONST_STR a, CONST_STR b, S32 n);

/****************************************************************************/

#undef memcpy

#if defined (DEBUG)
	#define memcpy(to,from,size) \
		do \
		{ \
			ASSERT(((CONST_STR)(to)) >= ((CONST_STR)(from))+(size) || ((CONST_STR)(from)) >= ((CONST_STR)(to))+(size)); \
			CopyMem((APTR)(from),(APTR)(to),(ULONG)(size)); \
		} \
		while(0)
#else
#define memcpy(to,from,size) ((void)CopyMem((APTR)(from),(APTR)(to),(ULONG)(size)))
#endif /* DEBUG */

/****************************************************************************/

#endif /* _SMBFS_H */
