
/*
** SMBFS for AmigaOS.
** Amiga port by Olaf Barthel and contributors.
** Inherited from Sharity-Light.
** Updated by Rene W. Olsen, 2026.
**
** SPDX-License-Identifier: GPL-2.0-only
*/

// --

/*
 * :ts=4
 *
 * sock.c
 *
 * Copyright (C) 1995 by Paal-Kr. Engstad and Volker Lendecke
 * Modified by Christian Starkjohann <cs -at- hal -dot- kph -dot- tuwien -dot- ac -dot- at>
 * Modified for use with AmigaOS by Olaf Barthel <obarthel -at- gmx -dot- net>
 */

#include "smbfs.h"

/*****************************************************************************/

#include "smb_fs.h"
#include "smb.h"
#include "smbno.h"

/*****************************************************************************/

/* Some message size calculations include the size of the NetBIOS session
 * header, which may not be necessary. The "message size" in question is not
 * the same as the underlying transport layer, which in this case is
 * NetBIOS over TCP.
 */
#define NETBIOS_HEADER_SIZE 4

/*****************************************************************************/

#include "dump_smb.h"
#include "errors.h"

/*****************************************************************************/

/* Byte offsets into the packet buffer reference the following data
 * (with the first four octets used by the NetBIOS session header):
 *
 *  0:	WORD netbios_session[2]	= NetBIOS session header
 *  4:	BYTE smb_idf[4]			= contains 0xFF, 'SMB'
 *  8:	BYTE smb_com			= command code
 *  9:	BYTE smb_rcls			= error code class
 * 10:	BYTE smb_reh			= reserved (contains AH if DOS INT-24 ERR)
 * 11:	WORD smb_err			= error code
 * 13:	BYTE smb_reb			= reserved
 * 14:	WORD smb_res[7]			= reserved
 * 28:	WORD smb_tid			= tree id #
 * 30:	WORD smb_pid			= caller's process id #
 * 32:	WORD smb_uid			= user id #
 * 34:	WORD smb_mid			= mutiplex id #
 * 36:	BYTE smb_wct			= count of parameter words
 * 37:	WORD smb_vwv[]			= variable # words of params
 * 39:	WORD smb_bcc			= # bytes of data following
 * 41:	BYTE smb_data[]			= data bytes
 */

/*****************************************************************************/

static INLINE S32
smb_len (const U8 * packet)
{
	/* This returns the payload length stored in the NetBIOS session header. */
	return (((S32)(packet[1] & 0x1)) << 16) | (((S32)packet[2]) << 8) | (packet[3]);
}

static INLINE U8 *
smb_encode_smb_length (U8 * p, S32 len)
{
	/* 0x00 = NetBIOS session message */
	p[0] = 0;

	/* Length is a 17-bit integer, the most significant
	 * bit of which goes into bit #0. The other 7 bits
	 * are reserved.
	 */
	p[1] = (len >> 16) & 1;

	/* Payload length in network byte order
	 * (least significant 16 bits).
	 */
	p[2] = (len & 0xFF00) >> 8;
	p[3] = (len & 0xFF);

	return &p[4];
}

/*****************************************************************************/

static S32
startup_time_left(const struct smb_server *server, struct timeval *tv)
{
	U64 now;
	U64 remaining;

	now = get_uptime_microseconds();

	if (now >= server->startup_deadline_us)
	{
		errno = ETIMEDOUT;
		return(-1);
	}

	remaining = server->startup_deadline_us - now;
	tv->tv_sec = remaining / 1000000;
	tv->tv_usec = remaining % 1000000;

	return(0);
}

static S32
apply_startup_timeout(const struct smb_server *server, S32 fd, S32 option)
{
	struct timeval tv;

	if (server->startup_deadline_us == 0)
		return(0);

	if (startup_time_left(server, &tv) < 0)
		return(-1);

	return(setsockopt(fd, SOL_SOCKET, option, &tv, sizeof(tv)));
}

/* Attempt to receive all the incoming data, even if recv() returns only
 * parts of the total number of bytes requested. Returns the number of bytes
 * read or, in case of error, a negative number.
 */
static INLINE S32
receive_all(const struct smb_server *server, S32 fd, PTR _data, S32 len)
{
	U8 *data = _data;
	S32 result = 0;
	S32 n;

	ASSERT( data != NULL || len == 0 );

	for(;;)
	{
		if (apply_startup_timeout(server, fd, SO_RCVTIMEO) < 0)
			return(-1);

		PROFILE_OFF();

		n = recv(fd, data, len, 0);

		PROFILE_ON();

		if(n < 0)
		{
			result = -1;
			break;
		}

		result += n;

		len -= n;

		/* Stop as soon as all the requested data has been
		 * read, or there is no more data to be read (n == 0).
		 */
		if(len == 0 || n == 0)
			break;

		data += n;
	}

	return(result);
}

/*****************************************************************************/

/* Attempt to transmit all the incoming data, even if send() returns only
 * parts of the total number of bytes to be sent. Returns the total number of
 * bytes transmitted or, in case of error, a negative number.
 * 
 * send() is documented to not necessarily transport as much data as
 * requested, just like recv(), so we just play it safe here.
 */
static INLINE S32
send_all(const struct smb_server *server, S32 fd, CONST_PTR _data, S32 len)
{
	const U8 *data = _data;
	S32 result = 0;
	S32 n;

	ASSERT( data != NULL || len == 0 );

	while(len > 0)
	{
		if (apply_startup_timeout(server, fd, SO_SNDTIMEO) < 0)
			return(-1);

		PROFILE_OFF();

		n = send(fd, (PTR)data, len, 0);

		PROFILE_ON();

		if(n <= 0)
		{
			if(n == 0)
				errno = EPIPE;

			result = -1;
			break;
		}

		result += n;

		data += n;

		len -= n;
	}

	return(result);
}

/*****************************************************************************/

/* A successful sendmsg() can leave part of either buffer unsent. */
static S32
send_frame(const struct smb_server *server, S32 sock_fd, CONST_PTR header, S32 header_length, CONST_PTR data, S32 data_length)
{
	struct msghdr msg;
	struct iovec iov[2];
	S32 result;
	S32 sent;

	memset(&msg, 0, sizeof(msg));

	msg.msg_iov = iov;
	msg.msg_iovlen = 2;

	iov[0].iov_base = (PTR)header;
	iov[0].iov_len = header_length;
	iov[1].iov_base = (PTR)data;
	iov[1].iov_len = data_length;

	if (apply_startup_timeout(server, sock_fd, SO_SNDTIMEO) < 0)
		return(-1);

	PROFILE_OFF();
	result = sendmsg(sock_fd, &msg, 0);
	PROFILE_ON();

	if (result <= 0)
	{
		if (result == 0)
			errno = EPIPE;

		return -1;
	}

	if (result < header_length)
	{
		if (send_all(server, sock_fd, (const U8 *)header + result, header_length - result) < 0)
			return -1;

		sent = 0;
	}
	else
	{
		sent = result - header_length;
	}

	if (sent < data_length)
	{
		if (send_all(server, sock_fd, (const U8 *)data + sent, data_length - sent) < 0)
			return -1;
	}

	return header_length + data_length;
}

/*****************************************************************************/

/* Read the next NetBIOS frame and discard it. The primary purpose
 * of this function is to receive and ignore NetBIOS "keep alive"
 * messages.
 */
S32
smb_discard_netbios_frames(struct smb_server *server, S32 sock_fd, S32 * error_ptr)
{
	U8 netbios_session_buf[NETBIOS_HEADER_SIZE];
	S32 netbios_session_payload_size;
	S32 result;

	ENTER();

	ASSERT( server != NULL );
	ASSERT( error_ptr != NULL );

	/* Read the NetBIOS session header (rfc-1002, section 4.3.1) */
	result = receive_all (server, sock_fd, netbios_session_buf, NETBIOS_HEADER_SIZE);
	if (result < 0)
	{
		(*error_ptr) = errno;

		D(("recv error = %ld", (*error_ptr)));
		goto out;
	}

	if (result < NETBIOS_HEADER_SIZE)
	{
		D(("expected %ld bytes, got %ld", NETBIOS_HEADER_SIZE, result));

		(*error_ptr) = error_end_of_file;

		result = -1;
		goto out;
	}

	/* Check the session type. */
	switch (netbios_session_buf[0])
	{
		/* 0x00 == session message */
		case 0x00:

			SHOWMSG("Got session message");
			break;

		/* 0x85 == session keepalive */
		case 0x85:

			SHOWMSG("Got session keepalive");
			break;

		/* 0x81 == session request */
		/* 0x82 == positive session response */
		/* 0x83 == negative session response */
		/* 0x84 == retarget session response */
		default:

			/* The session setup may need to know about the
			 * NetBIOS session response, but for any command
			 * these message types are invalid.
			 */
			D(("Invalid session header type 0x%02lx", netbios_session_buf[0]));

			(*error_ptr) = error_invalid_netbios_session;

			result = -1;
			goto out;
	}

	netbios_session_payload_size = (S32)smb_len(netbios_session_buf);
	SHOWVALUE(netbios_session_payload_size);

	if(netbios_session_payload_size > 0)
	{
		/* The length in the NetBIOS header is the raw data length (17 bits) */
		if (netbios_session_payload_size > server->transmit_buffer_allocation_size)
		{
			D(("Received length (%ld) > max_xmit (%ld)!", netbios_session_payload_size, server->transmit_buffer_allocation_size));

			(*error_ptr) = error_message_exceeds_buffer_size;

			result = -1;
			goto out;
		}

		result = receive_all (server, sock_fd, server->transmit_buffer, netbios_session_payload_size);
		if (result < 0)
		{
			(*error_ptr) = errno;

			D(("recv error = %ld", (*error_ptr)));
			goto out;
		}

		if (result < netbios_session_payload_size)
		{
			(*error_ptr) = error_end_of_file;
			result = -1;
			goto out;
		}
	}

 out:

	RETURN(result);
	return(result);
}

/*****************************************************************************/

/* The caller can only consume a frame once all requested bytes are present. */
static S32
receive_exact(const struct smb_server *server, S32 sock_fd, PTR target, S32 length, S32 *error_ptr)
{
	S32 result;

	if (length == 0)
		return 0;

	result = receive_all(server, sock_fd, target, length);
	if (result < 0)
	{
		(*error_ptr) = errno;
		return -1;
	}

	if (result != length)
	{
		(*error_ptr) = error_end_of_file;
		return -1;
	}

	return 0;
}

/* smb is positioned after the four-byte NetBIOS header. */
static S32
smb_response_header(const U8 *smb, S32 length, S32 *header_length, S32 *error_ptr)
{
	S32 words_end;

	if (length < 35)
	{
		(*error_ptr) = error_smb_message_too_short;
		return -1;
	}

	if (memcmp(smb, "\xffSMB", 4) != SAME)
	{
		(*error_ptr) = error_smb_message_signature_missing;
		return -1;
	}

	words_end = 33 + 2 * BVAL(smb, 32);
	if (words_end > length - 2)
	{
		(*error_ptr) = error_smb_message_too_short;
		return -1;
	}

	(*header_length) = words_end + 2;
	return 0;
}

static S32
smb_read_payload(const U8 *smb, S32 length, S32 header_length, S32 command,
	S32 capacity, S32 *offset, S32 *count, S32 *reported_count, S32 *error_ptr)
{
	S32 byte_count;

	(*offset) = header_length;
	(*count) = 0;
	(*reported_count) = 0;
	byte_count = WVAL(smb, header_length - 2);

	if (BVAL(smb, 4) != command)
	{
		(*error_ptr) = error_smb_message_invalid_command;
		return -1;
	}

	/* A failed read can be returned with no parameter words or byte area. */
	if (BVAL(smb, 5) != 0)
		return 0;

	if (command == SMBreadX)
	{
		if (BVAL(smb, 32) < 7)
		{
			(*error_ptr) = error_smb_message_invalid_word_count;
			return -1;
		}

		if (BVAL(smb, 32) >= 8 && WVAL(smb, 47) != 0)
		{
			(*error_ptr) = error_data_exceeds_buffer_size;
			return -1;
		}

		(*count) = WVAL(smb, 43);
		(*reported_count) = (*count);
		if ((*count) != 0)
			(*offset) = WVAL(smb, 45);
	}
	else
	{
		/* The caller has already received the three-byte core read prefix. */
		if (BVAL(smb, header_length) != 1)
		{
			(*error_ptr) = error_invalid_buffer_format;
			return -1;
		}

		(*offset) += 3;
		(*count) = WVAL(smb, header_length + 1);
		(*reported_count) = WVAL(smb, 33);
		if ((*count) > (*reported_count) || (*count) > byte_count - 3)
		{
			(*error_ptr) = error_smb_message_invalid_byte_count;
			return -1;
		}
	}

	if ((*reported_count) > capacity)
	{
		(*error_ptr) = error_data_exceeds_buffer_size;
		return -1;
	}

	/* Large ReadX responses can exceed the range of the SMB ByteCount. */
	if ((*offset) < header_length || (*offset) > length || (*count) > length - (*offset))
	{
		(*error_ptr) = error_smb_message_invalid_byte_count;
		return -1;
	}

	return 0;
}

/* For a regular SMB frame, target_capacity includes the stored NetBIOS header.
 * A raw read stores only the frame payload in its caller's buffer.
 */
static S32
smb_receive_raw (
	struct smb_server *server,
	S32 command,
	S32 sock_fd,
	U8 *target,
	S32 target_capacity,
	PTR input_payload,
	S32 input_payload_size,
	S32 want_header,
	S32 *error_ptr)
{
	U8 netbios_header[NETBIOS_HEADER_SIZE];
	S32 header_length;
	S32 bytes_in_target;
	S32 data_offset = 0;
	S32 data_count = 0;
	S32 reported_count;
	S32 split_read;
	S32 length;
	S32 result;

	result = -1;
	server->rcls = 0;
	server->err = 0;

	PROFILE_PUSH("SMB receive");

	for (;;)
	{
		if (receive_exact(server, sock_fd, netbios_header, NETBIOS_HEADER_SIZE, error_ptr) < 0)
			goto out;

		length = smb_len(netbios_header);
		if (netbios_header[0] != 0x85)
			break;

		if (length != 0)
		{
			(*error_ptr) = error_invalid_netbios_session;
			goto out;
		}
	}

	if (command < 0)
	{
		if (netbios_header[0] < 0x82 || netbios_header[0] > 0x84)
		{
			(*error_ptr) = error_invalid_netbios_session;
			goto out;
		}
	}
	else if (netbios_header[0] != 0x00)
	{
		(*error_ptr) = error_invalid_netbios_session;
		goto out;
	}

	if (want_header)
		target_capacity -= NETBIOS_HEADER_SIZE;

	if (length > target_capacity)
	{
		(*error_ptr) = error_message_exceeds_buffer_size;
		goto out;
	}

	if (want_header)
	{
		memcpy(target, netbios_header, NETBIOS_HEADER_SIZE);
		target += NETBIOS_HEADER_SIZE;
	}

	split_read = want_header && command >= 0 && input_payload != NULL &&
	             (U32)length > server->smb_read_threshold;
	bytes_in_target = split_read && length >= 35 ? 33 : length;
	if (receive_exact(server, sock_fd, target, bytes_in_target, error_ptr) < 0)
		goto out;

	if (want_header && command >= 0)
	{
		if (smb_response_header(target, length, &header_length, error_ptr) < 0)
			goto out;

		if (split_read)
		{
			if (receive_exact(server, sock_fd, target + bytes_in_target,
			                  header_length - bytes_in_target, error_ptr) < 0)
				goto out;

			bytes_in_target = header_length;
		}

		if (WVAL(target, header_length - 2) > length - header_length)
		{
			(*error_ptr) = error_smb_message_invalid_byte_count;
			goto out;
		}

		if (input_payload != NULL)
		{
			if (command == SMBread && BVAL(target, 4) == command && BVAL(target, 5) == 0)
			{
				if (BVAL(target, 32) != 5)
				{
					(*error_ptr) = error_smb_message_invalid_word_count;
					goto out;
				}

				if (length - header_length < 3 || WVAL(target, header_length - 2) < 3)
				{
					(*error_ptr) = error_smb_message_invalid_byte_count;
					goto out;
				}

				if (split_read)
				{
					if (receive_exact(server, sock_fd, target + bytes_in_target, 3, error_ptr) < 0)
						goto out;

					bytes_in_target += 3;
				}
			}

			if (smb_read_payload(target, length, header_length, command, input_payload_size,
			                     &data_offset, &data_count, &reported_count, error_ptr) < 0)
				goto out;

			if (split_read)
			{
				if (receive_exact(server, sock_fd, target + bytes_in_target,
				                  data_offset - bytes_in_target, error_ptr) < 0 ||
				    receive_exact(server, sock_fd, input_payload, data_count, error_ptr) < 0)
					goto out;

				bytes_in_target = data_offset + data_count;
				if (receive_exact(server, sock_fd, target + bytes_in_target,
				                  length - bytes_in_target, error_ptr) < 0)
					goto out;
			}
			else if (data_count > 0)
			{
				memcpy(input_payload, target + data_offset, data_count);
			}

			if (reported_count > data_count)
				memset((U8 *)input_payload + data_count, 0, reported_count - data_count);
		}
	}

#if defined(DUMP_SMB)
	dump_netbios_header(__FILE__, __LINE__, netbios_header,
	                   command < 0 ? target : NULL, command < 0 ? length : 0);

	/* A split read stores its command header and file data separately. */
	if (split_read)
	{
		dump_smb(__FILE__, __LINE__, TRUE, target, data_offset,
		         smb_packet_to_consumer, server->max_recv);
		dump_smb(__FILE__, __LINE__, TRUE, input_payload, data_count,
		         smb_packet_to_consumer, server->max_recv);
	}
	else
	{
		dump_smb(__FILE__, __LINE__, !want_header, target, length,
		         smb_packet_to_consumer, server->max_recv);
	}
#endif

	result = length;

out:
	PROFILE_POP("SMB receive");
	return result;
}

static S32
smb_receive (
	struct smb_server *server,
	S32 command,
	S32 sock_fd,
	PTR input_payload,
	S32 payload_size,
	S32 *error_ptr)
{
	U8 *packet = server->transmit_buffer;
	S32 result;

	result = smb_receive_raw(server, command, sock_fd, packet,
	                         server->transmit_buffer_allocation_size,
	                         input_payload, payload_size, TRUE, error_ptr);

	if (result >= 0 && command >= 0)
	{
		server->rcls = BVAL(packet, smb_rcls);
		server->err = WVAL(packet, smb_err);
	}

	return result;
}

/* A transaction is complete once its fragments cover each advertised byte. */
static S32
smb_copy_trans2_fragment(U8 *destination, U8 *coverage, S32 total,
	const U8 *source, S32 bytes_start, S32 bytes_end, S32 displacement,
	S32 offset, S32 count, S32 *received, S32 *furthest)
{
	S32 i;
	U8 bit;

	if (count == 0)
		return 0;

	if (displacement > total || count > total - displacement ||
	    offset < bytes_start || offset > bytes_end || count > bytes_end - offset)
		return -1;

	for (i = displacement; i < displacement + count; i++)
	{
		bit = 1U << (i & 7);
		if (coverage[i / 8] & bit)
			return -1;

		coverage[i / 8] |= bit;
	}

	memcpy(destination + displacement, source + offset, count);
	(*received) += count;
	if (displacement + count > (*furthest))
		(*furthest) = displacement + count;

	return 0;
}

static S32
smb_receive_trans2 (
	struct smb_server *server,
	S32 command,
	S32 sock_fd,
	S32 *data_len_ptr,
	S32 *param_len_ptr,
	U8 **data_ptr,
	U8 **param_ptr,
	S32 *error_ptr)
{
	U8 *inbuf = server->transmit_buffer;
	U8 *data = NULL;
	U8 *param = NULL;
	U8 *coverage = NULL;
	S32 data_len = 0;
	S32 param_len = 0;
	S32 data_end = 0;
	S32 param_end = 0;
	S32 previous_data = 0;
	S32 previous_param = 0;
	S32 coverage_data_size = 0;
	S32 coverage_param_size;
	S32 first = TRUE;
	S32 total_data;
	S32 total_param;
	S32 byte_start;
	S32 byte_end;
	S32 word_count;
	S32 result;

	if (data_len_ptr != NULL)
		(*data_len_ptr) = 0;

	if (param_len_ptr != NULL)
		(*param_len_ptr) = 0;

	if (data_ptr != NULL)
		(*data_ptr) = NULL;

	if (param_ptr != NULL)
		(*param_ptr) = NULL;

	for (;;)
	{
		result = smb_receive(server, command, sock_fd, NULL, 0, error_ptr);
		if (result < 0)
			goto out;

		result = -1;
		if (BVAL(inbuf, smb_com) != command)
		{
			(*error_ptr) = error_smb_message_invalid_command;
			goto out;
		}

		if (server->rcls != 0)
		{
			(*error_ptr) = error_check_smb_error;
			goto out;
		}

		word_count = BVAL(inbuf, smb_wct);
		if (word_count < 10 || BVAL(inbuf, smb_vwv9) > word_count - 10)
		{
			(*error_ptr) = error_smb_message_invalid_word_count;
			goto out;
		}

		byte_start = 35 + 2 * word_count;
		byte_end = byte_start + WVAL(smb_base(inbuf), byte_start - 2);

		total_data = WVAL(inbuf, smb_tdrcnt);
		total_param = WVAL(inbuf, smb_tprcnt);

		if (first)
		{
			if (total_data > server->max_recv || total_param > server->max_recv)
			{
				(*error_ptr) = error_data_exceeds_buffer_size;
				goto out;
			}

			coverage_data_size = (total_data + 7) / 8;
			coverage_param_size = (total_param + 7) / 8;

			if (total_data > 0)
				data = malloc(total_data);

			if (total_param > 0)
				param = malloc(total_param);

			if (coverage_data_size + coverage_param_size > 0)
				coverage = calloc(coverage_data_size + coverage_param_size, 1);

			if ((total_data > 0 && data == NULL) ||
			    (total_param > 0 && param == NULL) ||
			    (coverage_data_size + coverage_param_size > 0 && coverage == NULL))
			{
				(*error_ptr) = ENOMEM;
				goto out;
			}
		}
		/* A later fragment may lower the advertised totals. */
		else if (total_data > previous_data || total_param > previous_param ||
		         total_data < data_end || total_param < param_end)
		{
			(*error_ptr) = error_invalid_parameter_size;
			goto out;
		}

		if (smb_copy_trans2_fragment(data, coverage, total_data, smb_base(inbuf), byte_start,
		        byte_end, WVAL(inbuf, smb_drdisp), WVAL(inbuf, smb_droff),
		        WVAL(inbuf, smb_drcnt), &data_len, &data_end) < 0 ||
		    smb_copy_trans2_fragment(param, coverage != NULL ? coverage + coverage_data_size : NULL,
		        total_param, smb_base(inbuf), byte_start, byte_end, WVAL(inbuf, smb_prdisp),
		        WVAL(inbuf, smb_proff), WVAL(inbuf, smb_prcnt), &param_len, &param_end) < 0)
		{
			(*error_ptr) = error_invalid_parameter_size;
			goto out;
		}

		if (data_len == total_data && param_len == total_param)
			break;

		if (WVAL(inbuf, smb_drcnt) == 0 && WVAL(inbuf, smb_prcnt) == 0 &&
		    (first || (total_data == previous_data && total_param == previous_param)))
		{
			(*error_ptr) = error_invalid_parameter_size;
			goto out;
		}

		first = FALSE;
		previous_data = total_data;
		previous_param = total_param;
	}

	if (param_ptr != NULL && param_len_ptr != NULL)
	{
		(*param_ptr) = param;
		(*param_len_ptr) = param_len;
		param = NULL;
	}

	if (data_ptr != NULL && data_len_ptr != NULL)
	{
		(*data_ptr) = data;
		(*data_len_ptr) = data_len;
		data = NULL;
	}

	result = 0;

out:
	free(coverage);
	free(param);
	free(data);

	return result;
}

void
smb_release (struct smb_server *server)
{
	if (server->mount_data.fd >= 0)
	{
		PROFILE_OFF();

		CloseSocket (server->mount_data.fd);

		PROFILE_ON();

		server->mount_data.fd = -1;
	}

	server->state = CONN_INVALID;
}

S32
smb_set_socket_timeout (struct smb_server *server, S32 timeout, S32 *error_ptr)
{
	struct timeval tv;

	tv.tv_sec = timeout;
	tv.tv_usec = 0;

	if (setsockopt(server->mount_data.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0 ||
	    setsockopt(server->mount_data.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0)
	{
		(*error_ptr) = errno;
		return(-1);
	}

	return(0);
}

S32
smb_connect (struct smb_server *server, S32 timeout, S32 * error_ptr)
{
	S32 enabled = TRUE;
	S32 result;

	PROFILE_OFF();

	ASSERT( server != NULL );
	ASSERT( error_ptr != NULL );

	if(server->mount_data.fd < 0)
	{
		SHOWMSG("network socket needs to be opened");

		result = socket (AF_INET, SOCK_STREAM, 0);
		if (result < 0)
		{
			server->state = CONN_INVALID;

			(*error_ptr) = errno;

			goto out;
		}

		server->mount_data.fd = result;
	}

	D(("connecting to server %s:%ld with socket %ld",
		Inet_NtoA(server->mount_data.addr.sin_addr.s_addr),
		ntohs(server->mount_data.addr.sin_port),
		server->mount_data.fd));

	/* Wait a certain time period for the connection attempt to succeed? */
	if(timeout > 0)
	{
		S32 non_blocking_io;
		struct timeval tv;
		fd_set write_fds;

		/* Switch the socket into non-blocking mode, so that we
		 * may start the connection attempt and wait for it to
		 * either succeed or fail.
		 */
		non_blocking_io = TRUE;

		result = IoctlSocket(server->mount_data.fd, FIONBIO, &non_blocking_io);
		if(result < 0)
		{
			server->state = CONN_INVALID;

			(*error_ptr) = errno;

			goto out;
		}

		FD_ZERO(&write_fds);
		FD_SET(server->mount_data.fd,&write_fds);

		memset(&tv,0,sizeof(tv));

		tv.tv_sec = timeout;

		result = connect(server->mount_data.fd, (struct sockaddr *)&server->mount_data.addr, sizeof(struct sockaddr_in));
		if (result < 0)
		{
			(*error_ptr) = errno;
			if ((*error_ptr) == EINPROGRESS || (*error_ptr) == EWOULDBLOCK || (*error_ptr) == EALREADY)
			{
				if (server->startup_deadline_us != 0 && startup_time_left(server, &tv) < 0)
				{
					(*error_ptr) = errno;
					server->state = CONN_INVALID;
					goto out;
				}

				result = WaitSelect(server->mount_data.fd + 1, NULL, &write_fds, NULL, &tv, NULL);
				if (result > 0)
				{
					socklen_t len;
					S32 error;

					len = sizeof(error);
					result = getsockopt(server->mount_data.fd, SOL_SOCKET, SO_ERROR, &error, &len);
					if (result < 0)
					{
						(*error_ptr) = errno;
					}
					else if (error != 0)
					{
						(*error_ptr) = error;
						result = -1;
					}
				}
				else
				{
					(*error_ptr) = result == 0 ? ETIMEDOUT : errno;
					result = -1;
				}
			}
		}

		non_blocking_io = FALSE;
		if (IoctlSocket(server->mount_data.fd, FIONBIO, &non_blocking_io) < 0 && result >= 0)
		{
			(*error_ptr) = errno;
			result = -1;
		}

		if (result < 0)
		{
			server->state = CONN_INVALID;
			SHOWMSG("connection is invalid.");
			goto out;
		}

	}
	/* Wait almost indefinitely for the connection to
	 * be made.
	 */
	else
	{
		result = connect (server->mount_data.fd, (struct sockaddr *)&server->mount_data.addr, sizeof(struct sockaddr_in));
		if(result < 0)
		{
			D(("connect() has failed (errno=%ld)",errno));

			server->state = CONN_INVALID;

			(*error_ptr) = errno;

			goto out;
		}
	}

	/* Enable socket keepalives, for good measure. */
	setsockopt(server->mount_data.fd, SOL_SOCKET, SO_KEEPALIVE, &enabled, sizeof(enabled));

	/* Disable the Nagle algorithm for send() operations, causing the
	 * data to be sent as soon as possible, rather than being subjected
	 * to traffic control/smoothing?
	 */
	if(server->tcp_no_delay)
		setsockopt(server->mount_data.fd, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled));

	/* Request specific socket receive/transmit buffer sizes? Note that
	 * this is a request, not a figure which the TCP/IP stack has to
	 * honour.
	 */
	if(server->socket_receive_buffer_size > 0)
		setsockopt(server->mount_data.fd, SOL_SOCKET, SO_RCVBUF, &server->socket_receive_buffer_size, sizeof(server->socket_receive_buffer_size));

	if(server->socket_send_buffer_size > 0)
		setsockopt(server->mount_data.fd, SOL_SOCKET, SO_SNDBUF, &server->socket_send_buffer_size, sizeof(server->socket_send_buffer_size));

	if (timeout > 0 && server->startup_deadline_us == 0)
	{
		D(("server timeout = %ld seconds", timeout));

		result = smb_set_socket_timeout(server, timeout, error_ptr);
	}

 out:

	PROFILE_ON();

	return(result);
}

/* If there was a network error, or data was left unread,
 * the best option is to close the server connection and
 * reopen it again.
 *
 * Here's where we decide whether closing the connection
 * makes sense, and then close it if necessary.
 */
void
smb_check_server_connection(struct smb_server *server, S32 error)
{
	S32 close_connection;

	switch(error)
	{
		case error_end_of_file:
		case error_invalid_netbios_session:
		case error_message_exceeds_buffer_size:
		case error_invalid_buffer_format:
		case error_data_exceeds_buffer_size:
		case error_invalid_parameter_size:
		case error_server_setup_incomplete:
		case error_server_connection_invalid:
		case error_smb_message_signature_missing:
		case error_smb_message_too_short:
		case error_smb_message_invalid_command:
		case error_smb_message_invalid_word_count:
		case error_smb_message_invalid_byte_count:

			close_connection = TRUE;
			break;

		default:

			close_connection = (error < error_end_of_file);
			break;
	}

	if(close_connection)
	{
		/* Stop means stop: EINTR is equivalent to Ctrl+C */
		if(error == EINTR)
			server->dont_retry = TRUE;

		smba_invalidate_all_inodes (server->abstraction);

		SHOWMSG("closing the server connection.");
		smb_release(server);

		server->state = CONN_INVALID;
	}
}

/* Returns number of bytes received (>= 0) or a negative value in
 * case of error.
 */
S32
smb_request (
	struct smb_server *server,
	S32 command,
	PTR input_payload,
	CONST_PTR output_payload,
	S32 payload_size,
	S32 * error_ptr)
{
	U8 *buffer = server->transmit_buffer;
	S32 sock_fd = server->mount_data.fd;
	S32 len, result;

	ASSERT( error_ptr != NULL );

	if ((sock_fd < 0) || (buffer == NULL))
	{
		SHOWMSG("Bad server!");

		(*error_ptr) = error_server_setup_incomplete;

		result = -1;
		goto out;
	}

	if (server->state != CONN_VALID)
	{
		SHOWMSG("Connection state is invalid");

		(*error_ptr) = error_server_connection_invalid;

		result = -1;
		goto out;
	}

	/* Length includes the NetBIOS session header (4 bytes), which
	 * is prepended to the packet to be sent.
	 */
	len = NETBIOS_HEADER_SIZE + smb_len (buffer);

	/* If there is a separate payload, only send the header
	 * here and take care of the payload later.
	 */
	if(output_payload != NULL && payload_size > 0)
	{
		ASSERT( payload_size < smb_len(buffer) );
		ASSERT( len > payload_size );

		/* Send SMB message header and payload separately? */
		if((U32)len > server->smb_write_threshold)
		{
			SHOWMSG("sending SMB message and payload separately");

			len -= payload_size;
		}
		/* No, combine both into a single chunk which will be
		 * transmitted with a single send(). This is intended
		 * to improve small write operation performance for
		 * which two separate send() operations may not succeed
		 * in nudging the TCP/IP stack to transmit the data just
		 * yet (Nagle algorithm, etc.).
		 */
		else
		{
			SHOWMSG("sending SMB message and payload in one chunk");

			memcpy(&buffer[len - payload_size], output_payload, payload_size);

			output_payload = NULL;
			payload_size = 0;
		}
	}

	D(("len = %ld, cmd = 0x%lx, input_payload=0x%08lx, output_payload=0x%08lx, payload_size=%ld",
		len,
		buffer[8],
		(U32)input_payload,
		(U32)output_payload,
		payload_size));

	#if defined(DUMP_SMB)
	dump_netbios_header(__FILE__,__LINE__,buffer,&buffer[NETBIOS_HEADER_SIZE],len);
	dump_smb(__FILE__,__LINE__,0,buffer+NETBIOS_HEADER_SIZE,len-NETBIOS_HEADER_SIZE,smb_packet_from_consumer,server->max_recv);
	#endif /* defined(DUMP_SMB) */

	if(output_payload != NULL && payload_size > 0)
	{
		/* Use two send() calls for header and payload? */
		if(!server->scatter_gather)
		{
			SHOWMSG("using two send() calls");

			result = send_all (server, sock_fd, buffer, len);
			if (result < 0)
			{
				D(("send() for %ld bytes failed (errno=%ld)", len, errno));

				(*error_ptr) = errno;

				goto out;
			}

			result = send_all (server, sock_fd, output_payload, payload_size);
			if (result < 0)
			{
				D(("payload send() for %ld bytes failed (errno=%ld)", payload_size, errno));

				(*error_ptr) = errno;

				goto out;
			}
		}
		/* No, use sendmsg() to transmit both header and payload
		 * in one single step.
		 */
		else
		{
			result = send_frame(server, sock_fd, buffer, len, output_payload, payload_size);
			if (result < 0)
			{
				(*error_ptr) = errno;
				goto out;
			}
		}
	}
	else
	{
		result = send_all (server, sock_fd, buffer, len);
		if (result < 0)
		{
			D(("send() for %ld bytes failed (errno=%ld)", len, errno));

			(*error_ptr) = errno;

			goto out;
		}
	}

	/* The session service handshake and SMB_COM_CREATE_DIRECTORY have
	 * different frame types even though the request passes command zero.
	 */
	result = smb_receive (server, buffer[0] == 0x81 ? -1 : command,
	                      sock_fd, input_payload, payload_size, error_ptr);

 out:

	if (result < 0)
		smb_check_server_connection(server,(*error_ptr));

	D(("result = %ld", result));

	return (result);
}

/* This is not really a trans2 request, we assume that you only have
 * one packet to send.
 */
S32
smb_trans2_request (
	struct smb_server *server,
	S32 command,
	S32 *data_len,
	S32 *param_len,
	U8 **data,
	U8 **param,
	S32 * error_ptr)
{
	U8 *buffer = server->transmit_buffer;
	S32 sock_fd = server->mount_data.fd;
	S32 len, result;

	ASSERT( error_ptr != NULL );

	if (server->state != CONN_VALID)
	{
		SHOWMSG("Connection state is invalid");

		(*error_ptr) = error_server_connection_invalid;

		result = -1;
		goto out;
	}

	/* Length includes the NetBIOS session header (4 bytes), which
	 * is prepended to the packet to be sent.
	 */
	len = NETBIOS_HEADER_SIZE + smb_len (buffer);

	D(("len = %ld cmd = 0x%02lx", len, buffer[8]));

	#if defined(DUMP_SMB)
	dump_netbios_header(__FILE__,__LINE__,buffer,NULL,0);
	dump_smb(__FILE__,__LINE__,0,buffer+NETBIOS_HEADER_SIZE,len-NETBIOS_HEADER_SIZE,smb_packet_from_consumer,server->max_recv);
	#endif /* defined(DUMP_SMB) */

	result = send_all (server, sock_fd, buffer, len);
	if (result < 0)
	{
		D(("send() for %ld bytes failed (errno=%ld)", len, errno));

		(*error_ptr) = errno;
		goto out;
	}

	result = smb_receive_trans2 (server, command, sock_fd, data_len, param_len, data, param, error_ptr);

 out:

	if (result < 0)
		smb_check_server_connection(server,(*error_ptr));

	D(("result = %ld", result));

	return result;
}

/* Perform the actual read operation for the SMBreadbraw command, for which
 * the transmit buffer has already been set up, ready to be used. This
 * function is called by smb_proc_read_raw().
 */
S32
smb_request_read_raw (struct smb_server *server, U8 *target, S32 max_len, S32 * error_ptr)
{
	U8 *buffer = server->transmit_buffer;
	S32 sock_fd = server->mount_data.fd;
	S32 len, result;

	ASSERT( error_ptr != NULL );

	if (server->state != CONN_VALID)
	{
		SHOWMSG("Connection state is invalid");

		(*error_ptr) = error_server_connection_invalid;

		result = -1;
		goto out;
	}

	/* Length includes the NetBIOS session header (4 bytes), which
	 * is prepended to the packet to be sent.
	 */
	len = NETBIOS_HEADER_SIZE + smb_len (buffer);

	D(("len = %ld cmd = 0x%02lx", len, buffer[8]));
	D(("target=%lx, max_len=%ld", (U32) target, max_len));
	D(("buffer=%lx, sock=%lx", (U32) buffer, (U32) sock_fd));

	#if defined(DUMP_SMB)
	dump_netbios_header(__FILE__,__LINE__,buffer,NULL,0);
	dump_smb(__FILE__,__LINE__,0,buffer+NETBIOS_HEADER_SIZE,len-NETBIOS_HEADER_SIZE,smb_packet_from_consumer,server->max_recv);
	#endif /* defined(DUMP_SMB) */

	/* Request that data should be read in raw mode. */
	result = send_all (server, sock_fd, buffer, len);
	if (result < 0)
	{
		D(("send() for %ld bytes failed (errno=%ld)", len, errno));

		(*error_ptr) = errno;

		goto out;
	}

	/* Wait for the raw data to be sent by the server. */
	result = smb_receive_raw (server, SMBreadbraw, sock_fd, target, max_len, NULL, 0, FALSE, error_ptr);

 out:

	if (result < 0)
		smb_check_server_connection(server,(*error_ptr));

	D(("result = %ld", result));

	return result;
}

/* smb_request_write_raw assumes that the request SMBwriteBraw has been
 * completed successfully, so that we can send the raw data now.
 */
S32
smb_request_write_raw (struct smb_server *server, const U8 * source, S32 length, S32 * error_ptr)
{
	U8 nb_header[NETBIOS_HEADER_SIZE];
	S32 sock_fd = server->mount_data.fd;
	S32 result;

	if (server->state != CONN_VALID)
	{
		SHOWMSG("Connection state is invalid");

		(*error_ptr) = error_server_connection_invalid;

		result = -1;
		goto out;
	}

	ASSERT( length <= 65535 );

	/* Prepare the NetBIOS header, which in this case is
	 * providing the length of the data to follow it.
	 */
	smb_encode_smb_length (nb_header, length);

	#if defined(DUMP_SMB)
	dump_netbios_header(__FILE__,__LINE__,nb_header,NULL,0);
	dump_smb(__FILE__,__LINE__,0,source,length,smb_packet_from_consumer,server->max_recv);
	#endif /* defined(DUMP_SMB) */

	/* Use two send() calls to transmit header and data? */
	if(!server->scatter_gather)
	{
		SHOWMSG("using two send() calls");

		/* Send the NetBIOS header. */
		result = send_all (server, sock_fd, nb_header, NETBIOS_HEADER_SIZE);
		if(result < 0)
		{
			D(("send() for %ld bytes failed (errno=%ld)", NETBIOS_HEADER_SIZE, errno));

			(*error_ptr) = errno;

			goto out;
		}

		/* Now send the data to be written. */
		result = send_all (server, sock_fd, source, length);
		if(result < 0)
		{
			D(("send() for %ld bytes failed (errno=%ld)", length, errno));

			(*error_ptr) = errno;

			goto out;
		}
	}
	/* No, use sendmsg() to transmit header and data in
	 * one single step.
	 */
	else
	{
		result = send_frame(server, sock_fd, nb_header, NETBIOS_HEADER_SIZE, source, length);
		if (result < 0)
		{
			(*error_ptr) = errno;
			goto out;
		}
	}

	/* Wait for the server to respond. */
	if(!server->write_behind)
	{
		result = smb_receive (server, SMBwritec, sock_fd, NULL, 0, error_ptr);
		if(result < 0)
			goto out;
	}
	else
	{
		SHOWMSG("not waiting for server to respond");
	}

	result = length;

 out:

	if (result < 0)
		smb_check_server_connection(server,(*error_ptr));

	D(("result = %ld", result));

	return result;
}

/*****************************************************************************/

/* Wait for DOS signals or for data on the active server connection. */
S32
smb1_wait_for_server ( smb1_server_t * server, ULONG * signals )
{
	fd_set read_fds;
	S32 server_fd;
	S32 n;

	server_fd = server->server.mount_data.fd;

	if ( server_fd < 0 )
	{
		return ( FALSE );
	}

	FD_ZERO ( &read_fds );
	FD_SET ( server_fd, &read_fds );

	PROFILE_OFF ();

	n = WaitSelect ( server_fd + 1, &read_fds, NULL, NULL, NULL, signals );

	PROFILE_ON ();

	if ( n > 0 )
	{
		S32 num_bytes;
		U8	data[4];
		S32 error;

		/* We need to pick up everything that might be waiting to be
		 * read, but we need to stop reading from the socket as soon
		 * as there is no further data.
		 */
		while ( TRUE )
		{
			/* Throw away what's waiting to be read. */
			num_bytes = smb_discard_netbios_frames ( &server->server, server_fd, &error );
			if ( num_bytes != -1 )
			{
				S32 non_blocking_io;

				SHOWMSG ( "checking for more data..." );

				PROFILE_OFF ();

				non_blocking_io = TRUE;
				IoctlSocket ( server_fd, FIONBIO, &non_blocking_io );

				/* If there's what might be one NetBIOS header worth
				 * of data waiting to be read, keep going.
				 */
				num_bytes = recv ( server_fd, data, sizeof ( data ), MSG_PEEK );
				if ( num_bytes < 0 )
					error = errno;

				non_blocking_io = FALSE;
				IoctlSocket ( server_fd, FIONBIO, &non_blocking_io );

				PROFILE_ON ();

				if ( num_bytes > 0 )
				{
					D ( ( "there's probably something waiting to be read... (%ld bytes)", num_bytes ) );
					continue;
				}

				SHOWMSG ( "no more data's waiting" );
			}

			/* If we ran into trouble we might want to shut down
			 * the server connection...
			 */
			if ( num_bytes < 0 && error != EWOULDBLOCK )
			{
				D ( ( "picked up trouble (error=%ld)", error ) );

				smb_check_server_connection ( &server->server, error );
			}

			SHOWMSG ( "and were'done here" );
			break;
		}
	}

	D ( ( "signals = 0x%08lx", *signals ) );

	return ( TRUE );
}
