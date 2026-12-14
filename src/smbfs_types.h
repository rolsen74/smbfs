
/*
** Original smbfs by Olaf Barthel and contributors.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-or-later
*/

// --

#ifndef SMBFS_TYPES_H
#define SMBFS_TYPES_H

#include <stdint.h>

// --

typedef uint8_t	 U8;
typedef uint16_t U16;
typedef uint32_t U32;
typedef uint64_t U64;

typedef int8_t	S8;
typedef int16_t S16;
typedef int32_t S32;
typedef int64_t S64;

typedef void * PTR;
typedef const void * CONST_PTR;
typedef char * STR;
typedef const char * CONST_STR;

// --

#endif /* SMBFS_TYPES_H */
