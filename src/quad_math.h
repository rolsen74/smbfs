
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

#ifndef _QUAD_MATH_H
#define _QUAD_MATH_H

#include "smbfs_types.h"

/****************************************************************************/

#ifndef EXEC_TYPES_H
#include <exec/types.h>
#endif /* EXEC_TYPES_H */

/****************************************************************************/

typedef struct
{
	U32 High;
	U32 Low;
} QUAD;

/****************************************************************************/

void multiply_32_by_32_to_64(U32 ab,U32 cd,QUAD * product);
U32 multiply_64_by_32_to_64(const QUAD * const abcd,U32 ef,QUAD * abcdef);
U32 divide_64_by_32(const QUAD * const dividend,U32 divisor,QUAD * quotient);
U32 add_64_plus_32_to_64(const QUAD * const a,U32 b,QUAD * ab);
U32 add_64_plus_64_to_64(const QUAD * const a,const QUAD * const b,QUAD * ab);
U32 subtract_64_from_64_to_64(const QUAD * const minuend,const QUAD * const subtrahend,QUAD * difference);
S32 compare_64_to_64(const QUAD * const a,const QUAD * const b);

/****************************************************************************/

#endif /* _QUAD_MATH_H */
