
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

#ifndef _ASSERT_H
#define _ASSERT_H 1

#include "smbfs_types.h"

/****************************************************************************/

/* IMPORTANT: If DEBUG is redefined, it must happen only here. This
 *            will cause all modules to depend upon it to be rebuilt
 *            by the smakefile (that is, provided the smakefile has
 *            all the necessary dependency lines in place).
 */

/*#define DEBUG*/

/****************************************************************************/

#ifndef _DOS_DOS_H
#include <dos/dos.h>
#endif /* _DOS_DOS_H */

/****************************************************************************/

#ifdef ASSERT
#undef ASSERT
#endif	/* ASSERT */

#define PUSH_ASSERTS()	PUSHDEBUGLEVEL(0)
#define PUSH_REPORTS()	PUSHDEBUGLEVEL(1)
#define PUSH_CALLS()	PUSHDEBUGLEVEL(2)
#define PUSH_ALL()	PUSHDEBUGLEVEL(2)
#define POP()		POPDEBUGLEVEL()

#if defined(DEBUG) && defined(__SASC)
 void _ASSERT(S32 x,CONST_STR xs,CONST_STR file,S32 line,CONST_STR function);
 void _SHOWVALUE(U32 value,S32 size,CONST_STR name,CONST_STR file,S32 line);
 void _SHOWPOINTER(CONST_PTR p,CONST_STR name,CONST_STR file,S32 line);
 void _SHOWSTRING(CONST_STR string,CONST_STR name,CONST_STR file,S32 line);
 void _SHOWMSG(CONST_STR msg,CONST_STR file,S32 line);
 void _ENTER(CONST_STR file,S32 line,CONST_STR function);
 void _LEAVE(CONST_STR file,S32 line,CONST_STR function);
 void _RETURN(CONST_STR file,S32 line,CONST_STR function,U32 result);
 void _DPRINTF_HEADER(CONST_STR file,S32 line);
 void _DPRINTF(CONST_STR format,...);
 void _DLOG(CONST_STR format,...);
 void _SETDEBUGFILE(BPTR file);
 S32  _SETDEBUGLEVEL(S32 level);
 void _PUSHDEBUGLEVEL(S32 level);
 void _POPDEBUGLEVEL(void);
 S32  _GETDEBUGLEVEL(void);
 void _SETPROGRAMNAME(CONST_STR name);
 void _INDENT(void);

 #define ASSERT(x)			_ASSERT((S32)(x),#x,__FILE__,__LINE__,__FUNC__)
 #define ENTER()			_ENTER(__FILE__,__LINE__,__FUNC__)
 #define LEAVE()			_LEAVE(__FILE__,__LINE__,__FUNC__)
 #define RETURN(r)			_RETURN(__FILE__,__LINE__,__FUNC__,(U32)r)
 #define SHOWVALUE(v)		_SHOWVALUE((U32)v,sizeof(v),#v,__FILE__,__LINE__)
 #define SHOWPOINTER(p)		_SHOWPOINTER(p,#p,__FILE__,__LINE__)
 #define SHOWSTRING(s)		_SHOWSTRING(s,#s,__FILE__,__LINE__)
 #define SHOWMSG(s)			_SHOWMSG(s,__FILE__,__LINE__)
 #define D(s)				do { _DPRINTF_HEADER(__FILE__,__LINE__); _DPRINTF s; } while(0)
 #define PRINTHEADER()		_DPRINTF_HEADER(__FILE__,__LINE__)
 #define PRINTF(s)			_DLOG s
 #define LOG(s)				do { _DPRINTF_HEADER(__FILE__,__LINE__); _DLOG("<%s()>:",__FUNC__); _DLOG s; } while(0)
 #define SETDEBUGLEVEL(l)	_SETDEBUGLEVEL(l)
 #define PUSHDEBUGLEVEL(l)	_PUSHDEBUGLEVEL(l)
 #define POPDEBUGLEVEL()	_POPDEBUGLEVEL()
 #define SETDEBUGFILE(f)	_SETDEBUGFILE(f)
 #define SETPROGRAMNAME(n)	_SETPROGRAMNAME(n)
 #define GETDEBUGLEVEL()	_GETDEBUGLEVEL()
 #define INDENT()			_INDENT()

 extern S32 __debug_level;

 #undef DEBUG
 #define DEBUG 1
#elif defined(DEBUG) && defined(__GNUC__)
 
#ifndef __amigaos4__
#define VARARGS68K
#endif /* __amigaos4__ */
 
 void _ASSERT(S32 x,CONST_STR xs,CONST_STR file,S32 line,CONST_STR function);
 void _SHOWVALUE(U32 value,S32 size,CONST_STR name,CONST_STR file,S32 line);
 void _SHOWPOINTER(CONST_PTR p,CONST_STR name,CONST_STR file,S32 line);
 void _SHOWSTRING(CONST_STR string,CONST_STR name,CONST_STR file,S32 line);
 void _SHOWMSG(CONST_STR msg,CONST_STR file,S32 line);
 void _ENTER(CONST_STR file,S32 line,CONST_STR function);
 void _LEAVE(CONST_STR file,S32 line,CONST_STR function);
 void _RETURN(CONST_STR file,S32 line,CONST_STR function,U32 result);
 void _DPRINTF_HEADER(CONST_STR file,S32 line);
 #if defined(__amigaos4__)
 /* RawDoFmt and VFPrintf consume an Amiga argument stream and support %b. */
 void VARARGS68K _DPRINTF(CONST_STR format,...);
 void VARARGS68K _DLOG(CONST_STR format,...);
 #else
 void VARARGS68K _DPRINTF(CONST_STR format,...) __attribute__ ((format (printf, 1, 2)));
 void VARARGS68K _DLOG(CONST_STR format,...) __attribute__ ((format (printf, 1, 2)));
 #endif
 void _SETDEBUGFILE(BPTR file);
 S32  _SETDEBUGLEVEL(S32 level);
 void _PUSHDEBUGLEVEL(S32 level);
 void _POPDEBUGLEVEL(void);
 S32  _GETDEBUGLEVEL(void);
 void _SETPROGRAMNAME(CONST_STR name);
 void _INDENT(void);

 #define ASSERT(x)			_ASSERT((S32)(x),#x,__FILE__,__LINE__,__FUNCTION__)
 #define ENTER()			_ENTER(__FILE__,__LINE__,__FUNCTION__)
 #define LEAVE()			_LEAVE(__FILE__,__LINE__,__FUNCTION__)
 #define RETURN(r)			_RETURN(__FILE__,__LINE__,__FUNCTION__,(U32)r)
 #define SHOWVALUE(v)		_SHOWVALUE((U32)v,sizeof(v),#v,__FILE__,__LINE__)
 #define SHOWPOINTER(p)		_SHOWPOINTER(p,#p,__FILE__,__LINE__)
 #define SHOWSTRING(s)		_SHOWSTRING(s,#s,__FILE__,__LINE__)
 #define SHOWMSG(s)			_SHOWMSG(s,__FILE__,__LINE__)
 #define D(s)				do { _DPRINTF_HEADER(__FILE__,__LINE__); _DPRINTF s; } while(0)
 #define PRINTHEADER()		_DPRINTF_HEADER(__FILE__,__LINE__)
 #define PRINTF(s)			_DLOG s
 #define LOG(s)				do { _DPRINTF_HEADER(__FILE__,__LINE__); _DLOG("<%s()>:",__FUNCTION__); _DLOG s; } while(0)
 #define SETDEBUGLEVEL(l)	_SETDEBUGLEVEL(l)
 #define PUSHDEBUGLEVEL(l)	_PUSHDEBUGLEVEL(l)
 #define POPDEBUGLEVEL()	_POPDEBUGLEVEL()
 #define SETDEBUGFILE(f)	_SETDEBUGFILE(f)
 #define SETPROGRAMNAME(n)	_SETPROGRAMNAME(n)
 #define GETDEBUGLEVEL()	_GETDEBUGLEVEL()
 #define INDENT()			_INDENT()

 extern S32 __debug_level;

 #undef DEBUG
 #define DEBUG 1
 
#ifndef __amigaos4__
#undef VARARGS68K
#endif /* __amigaos4__ */
 
#else
 #define ASSERT(x)			((void)0)
 #define ENTER()			((void)0)
 #define LEAVE()			((void)0)
 #define RETURN(r)			((void)0)
 #define SHOWVALUE(v)		((void)0)
 #define SHOWPOINTER(p)		((void)0)
 #define SHOWSTRING(s)		((void)0)
 #define SHOWMSG(s)			((void)0)
 #define D(s)				((void)0)
 #define PRINTHEADER()		((void)0)
 #define PRINTF(s)			((void)0)
 #define LOG(s)				((void)0)
 #define SETDEBUGLEVEL(l)	((void)0)
 #define PUSHDEBUGLEVEL(l)	((void)0)
 #define POPDEBUGLEVEL()	((void)0)
 #define SETPROGRAMNAME(n)	((void)0)
 #define SETDEBUGFILE(f)	((void)0)
 #define GETDEBUGLEVEL()	(0)
 #define INDENT()			((void)0)

 #ifdef DEBUG
 #undef DEBUG
 #endif /* DEBUG */

 #define DEBUG 0
#endif /* DEBUG */

/****************************************************************************/

#endif /* _ASSERT_H */
