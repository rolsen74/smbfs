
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

#include "smbfs.h"
#include "state.h"

#if defined(__amigaos4__)
extern struct UtilityIFace *IUtility;
#else
extern struct Library *UtilityBase;
#endif

// --

/* NetBIOS broadcast name query code courtesy of Christopher R. Hertel.
 * Thank you very much, Chris!
 */
struct addr_entry
{
	U16 flags;
	U8	address[4];
};

struct nmb_header
{
	U16 name_trn_id;
	U16 flags;
	U16 qdcount;
	U16 ancount;
	U16 nscount;
	U16 arcount;
};

static void
L1_Encode ( U8 * dst, CONST_STR name, const U8 pad, const U8 sfx )
{
	S32 i = 0;
	S32 j = 0;
	S32 k;

	while ( ( '\0' != name[i] ) && ( i < 15 ) )
	{
		k = ToUpper ( (U8)name[i] );
		i++;
		dst[j++] = 'A' + ( ( k & 0xF0 ) >> 4 );
		dst[j++] = 'A' + ( k & 0x0F );
	}

	i = 'A' + ( ( pad & 0xF0 ) >> 4 );
	k = 'A' + ( pad & 0x0F );

	while ( j < 30 )
	{
		dst[j++] = i;
		dst[j++] = k;
	}

	dst[30] = 'A' + ( ( sfx & 0xF0 ) >> 4 );
	dst[31] = 'A' + ( sfx & 0x0F );
	dst[32] = '\0';
}

static S32
L2_Encode ( U8 * dst, CONST_STR name, const U8 pad, const U8 sfx, CONST_STR scope )
{
	S32 lenpos;
	S32 i;
	S32 j;

	L1_Encode ( &dst[1], name, pad, sfx );

	dst[0] = 0x20;
	lenpos = 33;

	if ( '\0' != ( *scope ) )
	{
		do
		{
			for ( i = 0, j = ( lenpos + 1 ); ( '.' != scope[i] ) && ( '\0' != scope[i] ); i++, j++ )
			{
				dst[j] = ToUpper ( (U8)scope[i] );
			}

			dst[lenpos] = (U8)i;
			lenpos += i + 1;
			scope += i;
		} while ( '.' == ( *scope++ ) );

		dst[lenpos] = '\0';
	}

	return ( lenpos + 1 );
}

S32
BroadcastNameQuery ( CONST_STR name, CONST_STR scope, U8 * address )
{
	static const U8 header[12] = {
		0x07, 0xB0, /* 1964 == 0x07B0. */
		0x01, 0x10, /* Binary 0 0000 0010001 0000 */
		0x00, 0x01, /* One name query. */
		0x00, 0x00, /* Zero answers. */
		0x00, 0x00, /* Zero authorities. */
		0x00, 0x00	/* Zero additional. */
	};

	static const U8 query_tail[4] = { 0x00, 0x20, 0x00, 0x01 };

	struct timeval	   tv;
	fd_set			   read_fds;
	S32				   sock_fd;
	S32				   option_true = 1;
	struct sockaddr_in sox;
	struct nmb_header  nmb_header;
	U8				   buffer[512];
	S32				   total_len;
	S32				   i, n;
	S32				   result;
	struct servent *   s;

	ENTER ();

	PROFILE_OFF ();

	sock_fd = socket ( PF_INET, SOCK_DGRAM, IPPROTO_UDP );
	if ( sock_fd < 0 )
	{
		SHOWMSG ( "couldn't get the socket" );
		result = errno;
		goto out;
	}

	if ( setsockopt ( sock_fd, SOL_SOCKET, SO_BROADCAST, &option_true, sizeof ( option_true ) ) < 0 )
	{
		SHOWMSG ( "couldn't enable the broadcast option" );
		result = errno;
		goto out;
	}

	memset ( &sox, 0, sizeof ( sox ) );

	sox.sin_family		= AF_INET;
	sox.sin_addr.s_addr = htonl ( 0xFFFFFFFF );

	s = getservbyname ( "netbios-ns", "udp" );
	if ( s != NULL )
		sox.sin_port = s->s_port;
	else
		sox.sin_port = htons ( 137 );

	memcpy ( buffer, header, ( total_len = sizeof ( header ) ) );

	n = L2_Encode ( &buffer[total_len], name, ' ', '\0', scope );
	total_len += n;

	ASSERT ( total_len <= (S32)sizeof ( buffer ) );

	memcpy ( &buffer[total_len], query_tail, sizeof ( query_tail ) );
	total_len += sizeof ( query_tail );

	ASSERT ( total_len <= (S32)sizeof ( buffer ) );

	result = ENOENT;
	n	   = 0;

	/* Send the query packet; retry five times with a one-second
	 * delay in between.
	 */
	for ( i = 0; i < 5; i++ )
	{
		if ( sendto ( sock_fd, (PTR)buffer, total_len, 0, (struct sockaddr *)&sox, sizeof ( struct sockaddr_in ) ) < 0 )
		{
			SHOWMSG ( "could not send the packet" );
			result = errno;
			goto out;
		}

		/* Wait for a response to arrive. */
		tv.tv_sec  = 1;
		tv.tv_usec = 0;

		FD_ZERO ( &read_fds );
		FD_SET ( sock_fd, &read_fds );

		if ( WaitSelect ( sock_fd + 1, &read_fds, NULL, NULL, &tv, NULL ) > 0 )
		{
			n = recv ( sock_fd, buffer, sizeof ( buffer ), 0 );
			if ( n < 0 )
			{
				SHOWMSG ( "could not pick up the response packet" );
				result = errno;
				goto out;
			}
			else if ( n > 0 )
			{
				break;
			}
		}
	}

	/* Did we get anything at all? */
	if ( n > (S32)sizeof ( nmb_header ) )
	{
		/* Check whether the query was successful. */
		memcpy ( &nmb_header, buffer, sizeof ( nmb_header ) );
		if ( ( nmb_header.flags & 0xF ) == OK )
		{
			/* Find the NB/IP fields which directly follow
			 * the name.
			 */
			const U8 *name_end;

			name_end = memchr ( buffer + sizeof ( header ), 0, n - sizeof ( header ) );
			if ( name_end == NULL )
				goto out;

			for ( i = ( name_end - buffer ) + 1;
				  i < n - (S32)sizeof ( query_tail ); i++ )
			{
				if ( memcmp ( &buffer[i], query_tail, sizeof ( query_tail ) ) == SAME )
				{
					S32 start;

					/* This should be the start of the interesting bits;
					 * we skip the NB/IP fields and the TTL field.
					 */
					start = i + sizeof ( query_tail ) + sizeof ( S32 );
					if ( start <= n - (S32)sizeof ( U16 ) )
					{
						U16				  read_len;
						struct addr_entry addr_entry;

						/* This should be the read length. */
						memcpy ( &read_len, &buffer[start], 2 );

						/* Is there any useful and readable data attached? */
						if ( read_len >= sizeof ( addr_entry )
							 && start + (S32)sizeof ( read_len ) + (S32)sizeof ( addr_entry ) <= n )
						{
							/* Copy a single address entry; this should be
							 * just the one we need.
							 */
							memcpy ( &addr_entry, &buffer[start + sizeof ( read_len )], sizeof ( addr_entry ) );

							/* Copy the address field (IPv4 only). */
							memcpy ( address, addr_entry.address, 4 );

							result = 0;
						}
					}

					break;
				}
			}
		}
	}

out:

	if ( sock_fd >= 0 )
		CloseSocket ( sock_fd );

	PROFILE_ON ();

	RETURN ( result );
	return ( result );
}

/* This is the counterpart to the BroadcastNameQuery() function
 * which not only retrieves the name of the workstation, but also
 * the name of the workgroup, if possible.
 */
S32
SendNetBIOSStatusQuery ( struct sockaddr_in sox, STR server_name, S32 server_name_size, STR workgroup_name,
						 S32 workgroup_name_size )
{
	static const U8 query[]
		= { 0x07, 0xB2, /* 1970 == 0x07B2. */
			0x00, 0x00, /* Binary 0 0000 0010001 0000 */
			0x00, 0x01, /* One name query. */
			0x00, 0x00, /* Zero answers. */
			0x00, 0x00, /* Zero authorities. */
			0x00, 0x00, /* Zero additional. */

			/* Question name: "*" padded with \0 bytes, layer 2 encoded, NUL-terminated. */
			0x20, /* NetBIOS name format. */
			0x43, 0x4b, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41,
			0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x00,

			/* Question type: NBSTAT = 33 (NetBIOS status query) */
			0x00, 0x21,

			/* Question class: IN = 1 */
			0x00, 0x01 };

	static const U8 query_tail[4] = { 0x00, 0x21, 0x00, 0x01 };

	struct timeval	  tv;
	fd_set			  read_fds;
	S32				  sock_fd;
	struct nmb_header nmb_header;
	U8				  buffer[512];
	S32				  i, n;
	S32				  result;
	struct servent *  s;

	ENTER ();

	PROFILE_OFF ();

	if ( server_name != NULL && server_name_size > 0 )
	{
		server_name_size--;
		server_name[0] = '\0';
	}

	if ( workgroup_name != NULL && workgroup_name_size > 0 )
	{
		workgroup_name_size--;
		workgroup_name[0] = '\0';
	}

	sock_fd = socket ( PF_INET, SOCK_DGRAM, IPPROTO_UDP );
	if ( sock_fd < 0 )
	{
		SHOWMSG ( "couldn't get the socket" );
		result = errno;
		goto out;
	}

	s = getservbyname ( "netbios-ns", "udp" );
	if ( s != NULL )
		sox.sin_port = s->s_port;
	else
		sox.sin_port = htons ( 137 );

	result = ENOENT;
	n	   = 0;

	/* Send the query packet; retry five times with a one-second
	 * delay in between.
	 */
	for ( i = 0; i < 5; i++ )
	{
		if ( sendto ( sock_fd, (PTR)query, sizeof ( query ), 0, (struct sockaddr *)&sox, sizeof ( sox ) ) < 0 )
		{
			SHOWMSG ( "could not send the packet" );
			result = errno;
			goto out;
		}

		/* Wait for a response to arrive. */
		tv.tv_sec  = 1;
		tv.tv_usec = 0;

		FD_ZERO ( &read_fds );
		FD_SET ( sock_fd, &read_fds );

		if ( WaitSelect ( sock_fd + 1, &read_fds, NULL, NULL, &tv, NULL ) > 0 )
		{
			n = recv ( sock_fd, buffer, sizeof ( buffer ), 0 );
			if ( n < 0 )
			{
				SHOWMSG ( "could not pick up the response packet" );
				result = errno;
				goto out;
			}
			else if ( n > 0 )
			{
				break;
			}
		}
	}

	/* Did we get anything at all? */
	if ( n > (S32)sizeof ( nmb_header ) )
	{
		/* Check whether the query was successful, is a response,
		 * and if there is an answer in it.
		 */
		memcpy ( &nmb_header, buffer, sizeof ( nmb_header ) );

		D ( ( "status = %ld", ( nmb_header.flags & 0xF ) ) );
		D ( ( "is response = %s", ( nmb_header.flags & 0x8000 ) ? "yes" : "no" ) );
		D ( ( "number of answers = %ld", nmb_header.ancount ) );

		if ( ( nmb_header.flags & 0xF ) == OK && ( nmb_header.flags & 0x8000 ) != 0 && nmb_header.ancount > 0 )
		{
			/* Find the NB/IP fields which directly follow
			 * the name.
			 */
			const U8 *name_end;

			name_end = memchr ( buffer + sizeof ( nmb_header ), 0, n - sizeof ( nmb_header ) );
			if ( name_end == NULL )
				goto out;

			for ( i = ( name_end - buffer ) + 1;
				  i < n - (S32)sizeof ( query_tail ); i++ )
			{
				if ( memcmp ( &buffer[i], query_tail, sizeof ( query_tail ) ) == SAME )
				{
					S32 start;

					SHOWMSG ( "found a response" );

					/* This should be the start of the interesting bits;
					 * we skip the NB/IP fields and the TTL field.
					 */
					start = i + sizeof ( query_tail ) + sizeof ( S32 );
					if ( start <= n - (S32)sizeof ( U16 ) )
					{
						U16 data_length;

						/* Get the data length. */
						memcpy ( &data_length, &buffer[start], 2 );
						start += 2;

						SHOWVALUE ( data_length );

						if ( data_length > 0 && start + data_length <= n )
						{
							S32 number_of_names;

							number_of_names = buffer[start++];

							SHOWVALUE ( number_of_names );

							if ( number_of_names > 0 && number_of_names <= ( data_length - 1 ) / 18 )
							{
								CONST_STR server_name_record	= NULL;
								CONST_STR workgroup_name_record = NULL;
								CONST_STR s;
								U16		  flags;
								S32		  type;
								S32		  j, l;

								for ( j = 0;
									  j < number_of_names && ( server_name_record == NULL || workgroup_name_record == NULL );
									  j++ )
								{
									l = 15;

									s = (STR)&buffer[start];
									start += l;

									/* Remove padding. */
									while ( l > 0 && s[l - 1] == ' ' )
										l--;

									type = buffer[start++];

									memcpy ( &flags, &buffer[start], 2 );
									start += 2;

#if DEBUG
									{
										char name_copy[20];

										if ( l > (S32)( sizeof ( name_copy ) - 1 ) )
											l = sizeof ( name_copy ) - 1;

										memcpy ( name_copy, s, l );
										name_copy[l] = '\0';

										D ( ( "name='%s', len=%ld, type=%ld, flags=0x%04lx", name_copy, l, type, flags ) );
									}
#endif /* DEBUG */

									/* Not a group name, and name is active? */
									if ( ( flags & 0x8400 ) == 0x0400 )
									{
										if ( type == 0x00 ) /* workstation/redirector */
										{
											if ( server_name_record == NULL )
											{
												server_name_record = s;

												if ( server_name != NULL && server_name_size > 0 )
												{
													if ( l > server_name_size )
														l = server_name_size;

													memcpy ( server_name, s, l );
													server_name[l] = '\0';

													D ( ( "server name is '%s'", server_name ) );
												}

												result = OK;
											}
										}
									}
									/* Group name, and name is active? */
									else if ( ( flags & 0x8400 ) == 0x8400 )
									{
										if ( type == 0x00 ) /* workstation/redirector */
										{
											if ( workgroup_name_record == NULL )
											{
												workgroup_name_record = s;

												if ( workgroup_name != NULL && workgroup_name_size > 0 )
												{
													if ( l > workgroup_name_size )
														l = workgroup_name_size;

													memcpy ( workgroup_name, s, l );
													workgroup_name[l] = '\0';

													D ( ( "workgroup name is '%s'", workgroup_name ) );
												}

												result = OK;
											}
										}
									}
								}
							}
						}
						else
						{
							SHOWMSG ( "too much data" );
						}
					}
					else
					{
						SHOWMSG ( "nothing useful in there" );
					}

					break;
				}
			}
		}
	}
	else
	{
		D ( ( "didn't receive anything useful (n=%ld)", n ) );
	}

out:

	if ( sock_fd >= 0 )
		CloseSocket ( sock_fd );

	PROFILE_ON ();

	RETURN ( result );
	return ( result );
}
