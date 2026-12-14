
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
 * Name: smb_abstraction.c
 * Description: Smb abstraction layer.
 * Author: Christian Starkjohann <cs -at- hal -dot- kph -dot- tuwien -dot- ac -dot- at>
 * Date: 1996-12-31
 * Copyright: GNU-GPL
 *
 * Modified for use with AmigaOS by Olaf Barthel <obarthel -at- gmx -dot- net>
 */

#include "smbfs.h"
#include "errors.h"
#include "quad_math.h"

/*****************************************************************************/

#include "smb_fs.h"
#include "smb.h"
#include "smbno.h"

/*****************************************************************************/

/* File attributes will have to be refreshed after this many
 * seconds have passed since the last update.
 */
#define ATTR_CACHE_TIME	5

/* Default number of entries in the directory cache. */
#define DIRCACHE_SIZE 170

/*****************************************************************************/


/*****************************************************************************/

/* Mark the cache as valid and empty. */
static void
reset_dircache (dircache_t * dircache)
{
	ASSERT( dircache != NULL );

	dircache->eof = FALSE;
	dircache->cache_used = 0;
	dircache->is_valid = TRUE;
	dircache->sid = -1;
	dircache->close_sid = -1;
	dircache->num_entries_read = 0;
	dircache->cache_base = 0;
}

/*****************************************************************************/

/* Return the number of directory cache entries still
 * available to be filled with data.
 */
S32
get_dircache_entries_available(const dircache_t * dircache)
{
	ASSERT( dircache != NULL );
	ASSERT( dircache->cache_used <= dircache->cache_size );

	return(dircache->cache_size - dircache->cache_used);
}

/*****************************************************************************/

/* Get the first directory cache entry, or return NULL
 * if the cache has been invalidated.
 */
struct smb_dirent *
get_first_dircache_entry(dircache_t * dircache)
{
	struct smb_dirent * result;

	ASSERT( dircache != NULL );

	if(dircache->is_valid)
	{
		dircache->cache_used = 0;

		result = &dircache->cache[dircache->cache_used];
	}
	else
	{
		result = NULL;
	}

	return(result);
}

/*****************************************************************************/

/* Get the next available directory cache entry, or return
 * NULL if the cache has been exhauste (or is no longer valid).
 */
struct smb_dirent *
get_next_dircache_entry(dircache_t * dircache)
{
	struct smb_dirent * result = NULL;

	ASSERT( dircache != NULL );

	if(dircache->is_valid && dircache->cache_used < dircache->cache_size)
	{
		D(("read directory entry '%s', now %ld entries in cache (of %ld)",
			escape_name(dircache->cache[dircache->cache_used].complete_path),
			dircache->cache_used+1,
			dircache->cache_size));

		dircache->cache_used++;

		if(dircache->cache_used < dircache->cache_size)
			result = &dircache->cache[dircache->cache_used];
		else
			SHOWMSG("directory cache is now full");
	}

	return(result);
}

/*****************************************************************************/

/* Invalidate the directory cache, which has the effect that adding
 * new entries to it will fail until it has been reinitialized
 * by reset_dircache().
 */
static void
invalidate_dircache(dircache_t * dircache)
{
	ENTER();

	ASSERT( dircache != NULL );

	dircache->eof = TRUE;
	dircache->cache_used = dircache->base = 0;
	dircache->is_valid = FALSE;
	dircache->sid = -1;
	dircache->close_sid = -1;
	dircache->num_entries_read = 0;
	dircache->cache_base = 0;

	if(dircache->cache_for != NULL)
	{
		D(("invalidating directory cache for '%s'", escape_name(dircache->cache_for->dirent.complete_path)));

		dircache->cache_for->dircache = NULL;
		dircache->cache_for = NULL;
	}

	LEAVE();
}

/*****************************************************************************/

static void
free_dircache(dircache_t * dircache)
{
	S32 i;

	ASSERT( dircache != NULL );

	for (i = 0; i < dircache->cache_size; i++)
	{
		if(dircache->cache[i].complete_path != NULL)
			free(dircache->cache[i].complete_path);
	}

	free(dircache);
}

/*****************************************************************************/

static dircache_t *
allocate_dircache(S32 cache_size)
{
	const S32 complete_path_size = SMB_MAXNAMELEN + 1;
	dircache_t * result = NULL;
	dircache_t * dircache;
	S32 i;

	ENTER();

	if(cache_size < 1 || (size_t)cache_size >
	   (SIZE_MAX - sizeof(*dircache)) / sizeof(dircache->cache[0]))
	{
		RETURN(NULL);
		return(NULL);
	}

	dircache = malloc(sizeof(*dircache) + (size_t)cache_size * sizeof(dircache->cache[0]));
	if(dircache == NULL)
		goto out;

	memset(dircache, 0, sizeof(*dircache));
	dircache->cache_size = cache_size;

	/* Make sure that free_dircache() will not end up
	 * releasing invalid memory.
	 */
	for (i = 0; i < dircache->cache_size; i++)
		dircache->cache[i].complete_path = NULL;

	for (i = 0; i < dircache->cache_size; i++)
	{
		dircache->cache[i].complete_path = malloc (complete_path_size);
		if (dircache->cache[i].complete_path == NULL)
			goto out;

		dircache->cache[i].complete_path_size = complete_path_size;
	}

	invalidate_dircache(dircache);

	result = dircache;
	dircache = NULL;

 out:

	if(dircache != NULL)
		free_dircache(dircache);

	RETURN(result);
	return(result);
}

/*****************************************************************************/

static void
cleanup_server_dircache(struct smb1_server * server)
{
	dircache_t * dircache;

	while((dircache = (dircache_t *)RemHead((struct List *)&server->dircache_list)) != NULL)
		free_dircache(dircache);
}

/*****************************************************************************/

static S32
setup_server_dircache(struct smb1_server * server, S32 cache_size, S32 dircache_list_size)
{
	dircache_t * dircache;
	S32 result = -1;
	S32 i;

	if(dircache_list_size < 1)
		dircache_list_size = 1;

	for(i = 0 ; i < dircache_list_size ; i++)
	{
		dircache = allocate_dircache(cache_size);
		if(dircache == NULL)
			goto out;

		AddTail((struct List *)&server->dircache_list, (struct Node *)dircache);
	}

	server->dircache_list_size = dircache_list_size;

	result = 0;

 out:

	if(result != 0)
		cleanup_server_dircache(server);

	return(result);
}

/*****************************************************************************/

#ifdef USE_SPLAY_TREE

/* This is used by the splay tree functions to compare individual
 * key values. These key values are smb1_file_t addresses.
 */
static S32
compare_files_by_address ( const splay_key_t a, const splay_key_t b )
{
	uintptr_t address_a;
	uintptr_t address_b;

	address_a = (uintptr_t)a;
	address_b = (uintptr_t)b;

	return ( ( address_a > address_b ) - ( address_a < address_b ) );
}

// --

static S32
compare_files_by_name ( const splay_key_t a, const splay_key_t b )
{
	return ( compare_names ( a, b ) );
}
#endif /* USE_SPLAY_TREE */

/*****************************************************************************/

static void
init_open_file_list(smb1_server_t *res)
{
	NewList((struct List *)&res->open_files);

	#ifdef USE_SPLAY_TREE
	{
		splay_tree_init(&res->open_file_address_tree, compare_files_by_address);

		splay_tree_init(&res->open_file_name_tree, compare_files_by_name);
		res->open_file_name_tree.st_allow_duplicates = TRUE;
	}
	#endif /* USE_SPLAY_TREE */
}

/*****************************************************************************/

static S32
smba_connect (
	smba_connect_parameters_t *	connect_parameters,
	struct sockaddr_in			server_ip_addr,
	CONST_STR				tcp_service_name,
	S32							use_E,
	CONST_STR				workgroup_name,
	S32							cache_size,
	S32							opt_cache_tables,
	S32							max_transmit,
	S32							timeout,
	S32							opt_raw_smb,
	S32							opt_unicode,
	S32							opt_prefer_core_protocol,
	S32							opt_case_sensitive,
	S32							opt_session_setup_delay_unicode,
	S32							opt_write_behind,
	S32							opt_smb_request_write_threshold,
	S32							opt_smb_request_read_threshold,
	S32							opt_scatter_gather,
	S32							opt_tcp_no_delay,
	S32							opt_socket_receive_buffer_size,
	S32							opt_socket_send_buffer_size,
	S32 *						error_ptr,
	S32 *						smb_error_class_ptr,
	S32 *						smb_error_ptr,
	smb1_server_t **			smba_server_ptr)
{
	smb1_server_t *res;
	struct smb_mount_data data;
	char hostname[MAXHOSTNAMELEN], *s;
	struct servent * servent;
	S32 result = -1;

	(*smba_server_ptr) = NULL;

	res = malloc (sizeof(*res));
	if(res == NULL)
	{
		report_error("Not enough memory.");

		(*error_ptr) = ENOMEM;
		goto error_occured;
	}

	memset (res, 0, sizeof(*res));
	memset (&data, 0, sizeof (data));
	res->server.mount_data.fd = -1;
	memset (hostname, 0, sizeof (hostname));

	NewList ((struct List *)&res->dircache_list);

	/* Use raw SMB over TCP rather than NetBIOS? */
	if(opt_raw_smb)
		res->server.raw_smb = TRUE;

	D(("use raw SMB = %s",opt_raw_smb ? "yes" : "no"));

	/* Timeout for send/receive operations in seconds. */
	res->server.timeout = timeout;

	D(("send/receive/connect timeout = %ld seconds%s",timeout,timeout > 0 ? "" : " (= default timeout)"));

	/* Enable Unicode support if the server supports it, too. */
	res->server.use_unicode = opt_unicode;

	D(("use Unicode = %s",opt_unicode ? "yes" : "no"));

	/* Prefer SMB core protocol commands to NT1 commands, if possible. */
	res->server.prefer_core_protocol = opt_prefer_core_protocol;

	D(("prefer core protocol = %s",opt_prefer_core_protocol ? "yes" : "no"));

	/* Path names are case-sensitive. */
	res->server.case_sensitive = opt_case_sensitive;

	D(("path names are case sensitive = %s",opt_case_sensitive ? "yes" : "no"));

	/* Delay the use of Unicode strings during session setup. */
	res->server.session_setup_delay_unicode = opt_session_setup_delay_unicode;

	D(("delay use of unicode during session setup = %s",opt_session_setup_delay_unicode ? "yes" : "no"));

	/* Do not send SMB header and payload for write operations separately,
	 * but in a single chunk if their combined size is smaller than
	 * or equal to this threshold value.
	 */
	res->server.smb_write_threshold = opt_smb_request_write_threshold;

	D(("SMB write request threshold size = %ld bytes", res->server.smb_write_threshold));

	/* Do not receive SMB header and payload for read operations separately,
	 * but in a single chunk if their combined size is smaller than
	 * or equal to this threshold value.
	 */
	res->server.smb_read_threshold = opt_smb_request_read_threshold;

	D(("SMB read request threshold size = %ld bytes", res->server.smb_read_threshold));

	/* Use sendmsg() instead of send() where useful? */
	res->server.scatter_gather = opt_scatter_gather;

	D(("use sendmsg() instead of send() where useful = %s",opt_scatter_gather ? "yes" : "no"));

	/* Disable the Nagle algorithm, causing send() to immediately
	 * result in the data being transmitted?
	 */
	res->server.tcp_no_delay = opt_tcp_no_delay;

	/* Try to get the TCP/IP stack to use a specific
	 * receive/transmit buffer size?
	 */
	res->server.socket_receive_buffer_size = opt_socket_receive_buffer_size;
	res->server.socket_send_buffer_size = opt_socket_send_buffer_size;

	/* Enable asynchronous SMB_COM_WRITE_RAW operations? */
	res->server.write_behind = opt_write_behind;

	D(("use asynchronous SMB_COM_WRITE_RAW operations = %s",opt_write_behind ? "yes" : "no"));

	D(("cache size = %ld entries", cache_size));

	if(setup_server_dircache (res, cache_size, opt_cache_tables) < 0)
	{
		(*error_ptr) = ENOMEM;

		report_error("Directory cache initialization failed (%ld, %s).",(*error_ptr),posix_strerror(*error_ptr));
		goto error_occured;
	}

	strlcpy(data.workgroup_name,workgroup_name,sizeof(data.workgroup_name));

	D(("workgroup name = '%s'",workgroup_name));

	res->server.abstraction = res;

	if(gethostname (hostname, MAXHOSTNAMELEN) < 0)
	{
		(*error_ptr) = errno;
		report_error("Could not look up local host name (%ld, %s).",(*error_ptr),posix_strerror(*error_ptr));
		goto error_occured;
	}

	hostname[sizeof(hostname) - 1] = '\0';

	/* Only retain the host name, drop any domain names following it. */
	if ((s = strchr (hostname, '.')) != NULL)
		(*s) = '\0';

	D(("local host name = '%s'",hostname));

	D(("server ip address = %s",Inet_NtoA(server_ip_addr.sin_addr.s_addr)));

	data.addr = server_ip_addr;

	/* Override the default TCP service name or port
	 * number which smbfs should connect to on the
	 * server?
	 */
	if(tcp_service_name[0] != '\0')
	{
		/* Try to find a service whose name matches. */
		servent = getservbyname((STR)tcp_service_name,"tcp");
		if(servent != NULL)
		{
			data.addr.sin_port = servent->s_port;

			D(("using port number %ld",ntohs(data.addr.sin_port)));
		}
		else
		{
			S32 n;
			STR str;

			/* Try again, this time converting what's
			 * hopefully a number in the range
			 * valid for a TCP service.
			 */
			n = strtol(tcp_service_name,&str,10);
			if(str != tcp_service_name && (*str) == '\0')
			{
				if(0 < n && n < 65536)
				{
					data.addr.sin_port = htons (n);

					D(("using port number %ld",n));
				}
				else
				{
					report_error("Port number '%s' is out of range.", tcp_service_name);

					(*error_ptr) = EINVAL;
					goto error_occured;
				}
			}
			else
			{
				report_error("Invalid service '%s'.", tcp_service_name);

				(*error_ptr) = EINVAL;
				goto error_occured;
			}
		}
	}
	else if (res->server.raw_smb)
	{
		S32 port;

		servent = getservbyname("microsoft-ds","tcp");
		if(servent != NULL)
			port = servent->s_port;
		else
			port = htons (445);

		D(("using port number %ld",ntohs(port)));

		data.addr.sin_port = port;
	}
	else
	{
		S32 port;

		servent = getservbyname("netbios-ssn","tcp");
		if(servent != NULL)
			port = servent->s_port;
		else
			port = htons (139);

		D(("using port number %ld",ntohs(port)));

		data.addr.sin_port = port;
	}

	strlcpy (data.service, connect_parameters->service, sizeof(data.service));

	D(("service = '%s'",data.service));

	string_toupper (data.service);

	strlcpy (data.username, connect_parameters->username, sizeof(data.username));
	strlcpy (data.password, connect_parameters->password, sizeof(data.password));

	D(("user name = '%s'",data.username));

	data.given_max_xmit = max_transmit;

	D(("max transmit = %ld bytes",max_transmit));

	strlcpy (data.server_name, connect_parameters->server_name, sizeof(data.server_name));
	strlcpy (data.client_name, connect_parameters->client_name, sizeof(data.client_name));

	D(("server name = '%s'",data.server_name));
	D(("client name = '%s'",data.client_name));

	if (data.server_name[0] == '\0')
	{
		if (!res->server.raw_smb && strlen (connect_parameters->server_ipname) > 16)
		{
			report_error("Server name '%s' is too long for NetBIOS (%ld characters are possible).",connect_parameters->server_ipname,16);

			(*error_ptr) = ENAMETOOLONG;
			goto error_occured;
		}

		strlcpy (data.server_name, connect_parameters->server_ipname, sizeof(data.server_name));
	}

	string_toupper (data.server_name);

	if (data.client_name[0] == '\0')
	{
		if (!res->server.raw_smb && strlen (hostname) > 16)
		{
			report_error("Local host name '%s' is too long for NetBIOS (%ld characters are possible).", hostname, 16);

			(*error_ptr) = ENAMETOOLONG;
			goto error_occured;
		}

		strlcpy (data.client_name, hostname, sizeof(data.client_name));
		string_toupper (data.client_name);
	}

	data.fd = socket (AF_INET, SOCK_STREAM, 0);
	if (data.fd < 0)
	{
		(*error_ptr) = errno;
		report_error("socket() call failed (%ld, %s).", (*error_ptr), posix_strerror(*error_ptr));
		goto error_occured;
	}

	res->server.mount_data = data;

	init_open_file_list(res);

	if (smb_proc_connect (&res->server, error_ptr) < 0)
		goto error_occured;

	if (!use_E)
		res->supports_E_known = TRUE;

	(*smba_server_ptr) = res;
	res = NULL;

	result = 0;

 error_occured:

	if(res != NULL)
	{
		(*smb_error_class_ptr) = res->server.rcls;
		(*smb_error_ptr) = res->server.err;

		smb1_disconnect(res);
	}

	return result;
}

/*****************************************************************************/

void
smb1_disconnect (smb1_server_t * server)
{
	ASSERT( server != NULL );

	smb_release(&server->server);
	free(server->server.transmit_buffer);

	cleanup_server_dircache(server);

	free (server);
}

/*****************************************************************************/

static S32
file_attributes_are_stale(const smb1_file_t * f)
{
	S32 stale;

	ASSERT( f != NULL );

	if(f->attr_time == 0)
	{
		stale = TRUE;
	}
	else
	{
		U32 now = get_current_time();

		stale = (now > f->attr_time && (now - f->attr_time) > ATTR_CACHE_TIME);
	}

	return(stale);
}

/*****************************************************************************/

static S32
make_open (smb1_file_t * f, S32 need_fid, S32 writable, S32 truncate_file, S32 * error_ptr)
{
	smb1_server_t *server;
	S32 result;

	ENTER();

	if (!f->is_valid || (need_fid && !f->dirent.opened))
	{
		server = f->server;

		if (!f->is_valid || file_attributes_are_stale(f))
		{
			D(("file '%s' attributes %s",
				escape_name(f->dirent.complete_path),
				(!f->is_valid || f->attr_time == 0) ? "are not yet known" : "need to be updated"
			));

			if (!f->server->server.prefer_core_protocol && f->server->server.protocol >= PROTOCOL_LANMAN2)
			{
				SHOWMSG("using the LAN Manager 2.0 getattr() variant");

				result = smb_query_path_information (&server->server, f->dirent.complete_path, f->dirent.len, 0, &f->dirent, error_ptr);
			}
			else
			{
				SHOWMSG("using the legacy getattr() variant");

				result = smb_proc_getattr_core (&server->server, f->dirent.complete_path, f->dirent.len, &f->dirent, error_ptr);
			}

			if (result < 0)
				goto out;
		}

		if ((f->dirent.attr & SMB_FILE_ATTRIBUTE_DIRECTORY) == 0) /* a regular file */
		{
			if (f->server->server.protocol >= PROTOCOL_LANMAN2)
			{
				if(need_fid)
				{
					if(!f->dirent.opened)
					{
						D(("opening file '%s'", escape_name(f->dirent.complete_path)));

						SHOWMSG("using the LAN Manager 2.0 open() variant");

						result = smb_proc_open (&server->server, f->dirent.complete_path, f->dirent.len, writable, truncate_file, &f->dirent, error_ptr);
						if (result < 0)
							goto out;
					}
					else
					{
						D(("file '%s' is already open (fileid=0x%04lx)", escape_name(f->dirent.complete_path), f->dirent.fileid));
					}
				}
			}
			else if (need_fid || !server->supports_E_known || server->supports_E)
			{
				if(!f->dirent.opened)
				{
					D(("opening file '%s'", escape_name(f->dirent.complete_path)));

					SHOWMSG("using the legacy open() variant");

					result = smb_proc_open (&server->server, f->dirent.complete_path, f->dirent.len, writable, truncate_file, &f->dirent, error_ptr);
					if (result < 0)
						goto out;
				}
				else
				{
					D(("file '%s' is already open (fileid=0x%04lx)", escape_name(f->dirent.complete_path), f->dirent.fileid));
				}

				if (server->supports_E || !server->supports_E_known)
				{
					if (smb_proc_getattrE (&server->server, &f->dirent, error_ptr) < 0)
					{
						if (!server->supports_E_known)
						{
							server->supports_E_known	= TRUE;
							server->supports_E		= FALSE;
						} /* ignore errors here */
					}
					else
					{
						server->supports_E_known	= TRUE;
						server->supports_E		= TRUE;
					}
				}
			}
		}
		else
		{
			if (f->dircache != NULL)
			{
				D(("discarding the '%s' directory cache", escape_name(f->dirent.complete_path)));

				Remove((struct Node *)f->dircache);
				AddTail((struct List *)&server->dircache_list, (struct Node *)f->dircache);

				invalidate_dircache(f->dircache);
			}
		}

		f->attr_time	= get_current_time();
		f->is_valid		= TRUE;
	}

	result = 0;

 out:

	RETURN(result);
	return(result);
}

/*****************************************************************************/

static void
add_smba_file(smb1_server_t * s, smb1_file_t *f)
{
	AddTail ((struct List *)&s->open_files, (struct Node *)f);

	#ifdef USE_SPLAY_TREE
	{
		f->splay_address_node.sn_key = f;
		f->splay_address_node.sn_userdata = f;
		splay_tree_add(&s->open_file_address_tree, &f->splay_address_node);

		f->splay_name_node.sn_key = f->dirent.complete_path;
		f->splay_name_node.sn_userdata = f;
		splay_tree_add(&s->open_file_name_tree, &f->splay_name_node);
	}
	#endif /* USE_SPLAY_TREE */
}

/*****************************************************************************/

static void
remove_smba_file(smb1_server_t * s, smb1_file_t *f)
{
	Remove((struct Node *)f);

	#ifdef USE_SPLAY_TREE
	{
		splay_tree_remove(&s->open_file_address_tree, NULL, (splay_key_t)f);
		splay_tree_remove(&s->open_file_name_tree, &f->splay_name_node, f->splay_name_node.sn_key);
	}
	#endif /* USE_SPLAY_TREE */
}

/*****************************************************************************/

S32
smb1_open (
	smb1_server_t * s,
	CONST_STR name,
	S32 writable,
	S32 truncate_file,
	smb1_file_t ** file,
	S32 * error_ptr)
{
	smb1_file_t *f;
	S32 result;

	(*file) = NULL;

	f = malloc (sizeof(*f));
	if(f == NULL)
	{
		(*error_ptr) = ENOMEM;

		result = -1;
		goto out;
	}

	memset(f, 0, sizeof(*f));

	f->dirent.complete_path = (STR)name;
	f->dirent.len = strlen (name);
	f->server = s;

	D(("open '%s' (writable=%s, truncate_file=%s)",
		escape_name(name),
		writable ? "yes" : "no",
		truncate_file ? "yes" : "no"));

	result = make_open (f, open_dont_need_fid, writable, truncate_file, error_ptr);
	if (result < 0)
	{
		SHOWMSG("open failed");
		goto out;
	}

	add_smba_file(s, f);
	s->num_open_files++;

	D(("file has been 'opened', number of open files = %ld",s->num_open_files));

	(*file) = f;
	f = NULL;

 out:

	if (f != NULL)
		free (f);

	return result;
}

/*****************************************************************************/

static S32
write_attr (smb1_file_t * f, S32 * error_ptr)
{
	S32 result;

	D(("file '%s'", escape_name(f->dirent.complete_path)));

	D(("mtime = %lu",f->dirent.mtime));

	if(!f->server->server.prefer_core_protocol && f->server->server.protocol >= PROTOCOL_LANMAN2)
	{
		/* Copy these, because make_open() may overwrite them. */
		time_t mtime = f->dirent.mtime;
		time_t ctime = f->dirent.ctime;
		U32 attr = f->dirent.attr;

		D(("mtime = %lu",f->dirent.mtime));
		D(("ctime = %lu",f->dirent.ctime));

		SHOWMSG("using the LAN Manager 2.0 open() variant");

		result = make_open (f, open_need_fid, open_writable, open_dont_truncate, error_ptr);
		if (result < 0)
			goto out;

		D(("mtime = %lu",f->dirent.mtime));
		D(("ctime = %lu",f->dirent.ctime));

		f->dirent.mtime = mtime;
		f->dirent.ctime = ctime;
		f->dirent.attr = attr;

		result = smb_set_file_information (&f->server->server, &f->dirent, NULL, error_ptr);
		if (result < 0)
			goto out;

		f->attr_dirty = FALSE;
	}
	else
	{
		/* Copy these, because make_open() may overwrite them. */
		time_t mtime = f->dirent.mtime;
		time_t ctime = f->dirent.ctime;
		U32 attr = f->dirent.attr;

		D(("mtime = %lu",f->dirent.mtime));
		D(("ctime = %lu",f->dirent.ctime));

		SHOWMSG("using the legacy open() variant");

		result = make_open (f, open_dont_need_fid, open_writable, open_dont_truncate, error_ptr);
		if (result < 0)
			goto out;

		D(("mtime = %lu",f->dirent.mtime));
		D(("ctime = %lu",f->dirent.ctime));

		f->dirent.mtime = mtime;
		f->dirent.ctime = ctime;
		f->dirent.attr = attr;

		/* If the attributes need to be updated, we cannot use smb_proc_setattrE(),
		 * because that only updates the "time of last write access", but not the
		 * attributes.
		 */
		if(f->attr_dirty)
		{
			/* Update the attributes and the "time of last write access". */
			result = smb_proc_setattr_core (&f->server->server, f->dirent.complete_path, f->dirent.len, &f->dirent, error_ptr);
			if(result < 0)
				goto out;

			/* Now deal with the creation/access/modification times. */
			if (f->dirent.opened && f->server->supports_E)
			{
				result = smb_proc_setattrE (&f->server->server, f->dirent.fileid, &f->dirent, error_ptr);
				if(result < 0)
					goto out;
			}

			f->attr_dirty = FALSE;
		}
		/* Update the times. */
		else
		{
			if (f->dirent.opened && f->server->supports_E)
				result = smb_proc_setattrE (&f->server->server, f->dirent.fileid, &f->dirent, error_ptr);
			else
				result = smb_proc_setattr_core (&f->server->server, f->dirent.complete_path, f->dirent.len, &f->dirent, error_ptr);
		}
	}

 out:

	if (result < 0)
		f->attr_time = 0;

	return result;
}

/*****************************************************************************/

static S32
file_is_valid(smb1_server_t * s, const smb1_file_t * f)
{
	S32 is_valid;

	#ifndef USE_SPLAY_TREE
	{
		const smb1_file_t * file;

		is_valid = FALSE;

		for (file = (smb1_file_t *)s->open_files.mlh_Head ;
			file->node.mln_Succ != NULL ;
			file = (smb1_file_t *)file->node.mln_Succ)
		{
			if (file == f)
			{
				is_valid = TRUE;
				break;
			}
		}
	}
	#else
	{
		is_valid = (splay_tree_find(&s->open_file_address_tree, (splay_key_t)f) != NULL);
	}
	#endif /* USE_SPLAY_TREE */

	return(is_valid);
}

/*****************************************************************************/

void
smb1_close (smb1_server_t * s, smb1_file_t * f)
{
	ENTER();

	if (file_is_valid(s, f))
	{
		S32 ignored_error;

		remove_smba_file(s, f);

		if(f->attr_dirty)
			write_attr(f, &ignored_error);

		if (f->dirent.opened)
		{
			D(("closing file '%s' (fileid=0x%04lx)", escape_name(f->dirent.complete_path), f->dirent.fileid));

			/* Don't change the modification time. */
			smb_proc_close (&f->server->server, f->dirent.fileid, -1, &ignored_error);
		}

		/* release the directory cache */
		if (f->dircache != NULL)
		{
			if(f->dircache->is_valid)
				SHOWMSG("dropping directory cache");

			Remove((struct Node *)f->dircache);
			AddTail((struct List *)&s->dircache_list, (struct Node *)f->dircache);

			invalidate_dircache(f->dircache);
		}

		f->server->num_open_files--;

		D(("file closed, number of open files = %ld",f->server->num_open_files));

		free (f);
	}
	else
	{
		SHOWMSG("file seems to be invalid");
	}

	LEAVE();
}

/*****************************************************************************/

/* Match request offsets to the wire width and leave room for the final byte. */
static BOOL
range_fits_u32(const QUAD * offset, S32 len)
{
	return(offset->High == 0 && (U32)(len - 1) <= UINT32_MAX - offset->Low);
}

/* A successful write of a nonempty chunk must make progress. */
static S32
checked_transfer_result(S32 result, S32 count, S32 minimum, S32 * error_ptr)
{
	if(result >= 0 && (result < minimum || result > count))
	{
		(*error_ptr) = EIO;
		return(-1);
	}

	return(result);
}

S32
smb1_read (smb1_file_t * f, U8 *data, S32 len, const QUAD * const offset, S32 * error_ptr)
{
	S32 max_receive = f->server->server.max_recv;
	S32 num_bytes_read = 0;
	S32 result;

	if(len <= 0)
	{
		if(len == 0)
			return(0);

		(*error_ptr) = EINVAL;
		return(-1);
	}

	result = make_open (f, open_need_fid, open_read_only, open_dont_truncate, error_ptr);
	if (result < 0)
		goto out;

	D(("read %ld bytes from offset %s",len,convert_quad_to_string(offset)));

	/* SMB_COM_READ_ANDX supported? */
	if (f->server->server.protocol >= PROTOCOL_LANMAN1 && !f->server->server.prefer_core_protocol)
	{
		QUAD position_quad = (*offset);
		S32 max_readx_size;
		S32 count;

		/* Calculate the maximum number of bytes that could be transferred with
		 * a single SMBreadX packet...
		 *
		 * The message header accounts for
		 * 4(protocol)+1(command)+4(status)+1(flags)+2(flags2)+2(pidhigh)+
		 * 8(securityfeatures)+2(reserved)+2(tid)+2(pidlow)+2(uid)+2(mid)
		 * = 32 bytes
		 *
		 * The parameters of an SMB_COM_READ_ANDX response account for
		 * 1(wordcount)+1(andxcommand)+1(andxreserved)+2(andxoffset)+
		 * 2(available)+2(datacompactionmode)+2(reserved)+2(datalength)+
		 * 2(dataoffset)+10(reserved2)
		 * = 25 bytes
		 *
		 * The data part of an SMB_COM_READ_ANDX response account for
		 * 2(bytecount)+1(pad) = 3 bytes,
		 * not including the actual payload
		 *
		 * This leaves 'max_receive' - 60 for the payload.
		 */

		max_readx_size = (S32)min(f->server->server.max_buffer_size, 65535U + 60) - 60;

		if((f->server->server.capabilities & CAP_LARGE_READX) != 0)
			max_readx_size = 65535;

		/* ZZZ SMB_COM_READ_ANDX uses the packet buffer to receive
		 * the data, which is why there is another limit to how
		 * much data can be received.
		 */
		if(max_readx_size > f->server->server.transmit_buffer_size - 62)
			max_readx_size = f->server->server.transmit_buffer_size - 62;

		if(f->server->server.protocol < PROTOCOL_NT1 && !range_fits_u32(offset, len))
		{
			(*error_ptr) = EFBIG;
			result = -1;
			goto out;
		}

		D(("len = %ld, max_readx_size = %ld", len, max_readx_size));

		if(max_readx_size <= 0)
		{
			(*error_ptr) = EIO;
			result = -1;
			goto out;
		}

		do
		{
			count = min(len, max_readx_size);

			result = smb_proc_readx (&f->server->server, &f->dirent, &position_quad, count, data, error_ptr);
			result = checked_transfer_result(result, count, 0, error_ptr);
			if (result < 0)
				goto out;

			num_bytes_read += result;
			len -= result;
			add_64_plus_32_to_64(&position_quad,result,&position_quad);
			data += result;

			if(result < count)
			{
				D(("read returned fewer characters than expected (%ld < %ld)",result,count));
				break;
			}
		}
		while (len > 0);
	}
	/* SMB_COM_READ_RAW and SMB_COM_WRITE_RAW supported? */
	else if ((f->server->server.capabilities & CAP_RAW_MODE) != 0)
	{
		S32 max_raw_size = min(f->server->server.max_raw_size, 65535U);
		QUAD position_quad = (*offset);
		S32 n;

		if(min(max_raw_size, max_receive) <= 0)
		{
			(*error_ptr) = EIO;
			result = -1;
			goto out;
		}

		do
		{
			/* SMB_COM_READ_RAW can only read up to 65535 bytes. */
			n = min(len, 65535);

			/* The maximum number of bytes to be read in raw
			 * mode may be limited, too.
			 */
			if(n > max_raw_size)
				n = max_raw_size;

			/* Limit how much data we are prepared to receive? */
			if(n > max_receive)
				n = max_receive;

			result = smb_proc_read_raw (&f->server->server, &f->dirent, &position_quad, n, data, error_ptr);
			result = checked_transfer_result(result, n, 0, error_ptr);
			if(result < 0)
				goto out;

			num_bytes_read += result;
			len -= result;
			add_64_plus_32_to_64(&position_quad,result,&position_quad);
			data += result;

			if(result < n)
			{
				D(("read returned fewer characters than expected (%ld < %ld)",result,n));
				break;
			}
		}
		while(len > 0);
	}
	else
	{
		S32 max_size_smb_com_read;
		U32 position = offset->Low;
		S32 count;

		/* Calculate the maximum number of bytes that could be transferred with
		 * a single SMBread packet...
		 *
		 * 'max_buffer_size' is the maximum size of a complete SMB message
		 * including the message header, the parameter and data blocks.
		 *
		 * The message header accounts for
		 * 4(protocol)+1(command)+4(status)+1(flags)+2(flags2)+2(pidhigh)+
		 * 8(securityfeatures)+2(reserved)+2(tid)+2(pidlow)+2(uid)+2(mid)
		 * = 32 bytes
		 *
		 * The parameters of an SMB_COM_READ response account for
		 * 1(wordcount)+2(countofbytesreturned)+8(reserved)
		 * = 11 bytes
		 *
		 * The data part of an SMB_COM_READ response account for
		 * 2(bytecount)+1(bufferformat)+2(countofbytesread) = 5 bytes,
		 * not including the actual payload
		 *
		 * This leaves 'max_buffer_size' - 48 for the payload.
		 */
		/*max_size_smb_com_read = f->server->server.max_buffer_size - SMB_HEADER_LEN - 5 * 2 - 5;*/
		max_size_smb_com_read = (S32)min(f->server->server.max_buffer_size, 65535U + 48) - 48;

		/* ZZZ SMB_COM_READ uses the packet buffer to receive
		 * the data, which is why there is another limit to how
		 * much data can be received.
		 */
		if(max_size_smb_com_read > f->server->server.transmit_buffer_size - 48)
			max_size_smb_com_read = f->server->server.transmit_buffer_size - 48;

		if(!range_fits_u32(offset, len))
		{
			(*error_ptr) = EFBIG;
			result = -1;
			goto out;
		}

		if(min(max_size_smb_com_read, max_receive) <= 0)
		{
			(*error_ptr) = EIO;
			result = -1;
			goto out;
		}

		do
		{
			/* SMB_COM_READ can read only up to 65535 bytes anyway. */
			count = min(len, 65535);

			if(count > max_size_smb_com_read)
				count = max_size_smb_com_read;

			/* Limit how much data we are prepared to receive? */
			if(count > max_receive)
				count = max_receive;

			result = smb_proc_read (&f->server->server, &f->dirent, position, count, data, error_ptr);
			result = checked_transfer_result(result, count, 0, error_ptr);
			if (result < 0)
				goto out;

			num_bytes_read += result;
			len -= result;
			position += result;
			data += result;

			if(result < count)
			{
				D(("read returned fewer characters than expected (%ld < %ld)",result,count));
				break;
			}
		}
		while (len > 0);
	}

	result = num_bytes_read;

 out:

	if(result < 0 && num_bytes_read > 0)
		result = num_bytes_read;

	return result;
}

/*****************************************************************************/

S32
smb1_write (smb1_file_t * f, const U8 *data, S32 len, const QUAD * const offset, S32 * error_ptr)
{
	S32 num_bytes_written = 0;
	S32 max_buffer_size;
	S32 result;

	if(len <= 0)
	{
		if(len == 0)
			return(0);

		(*error_ptr) = EINVAL;
		return(-1);
	}

	result = make_open (f, open_need_fid, open_writable, open_dont_truncate, error_ptr);
	if (result < 0)
		goto out;

	D(("maximum buffer size = %ld", f->server->server.max_buffer_size));

	max_buffer_size = min(f->server->server.max_buffer_size, 65535U + 64);

	/* SMB_COM_WRITE_ANDX supported? */
	if (f->server->server.protocol >= PROTOCOL_LANMAN1 && !f->server->server.prefer_core_protocol)
	{
		QUAD position_quad = (*offset);
		S32 max_writex_size;
		S32 n;

		/* Calculate the maximum number of bytes that could be transferred with
		 * a single SMB_COM_WRITE_ANDX packet...
		 *
		 * 'max_buffer_size' is the maximum size of a complete SMB message
		 * including the message header, the parameter and data blocks.
		 *
		 * The message header accounts for
		 * 4(protocol)+1(command)+4(status)+1(flags)+2(flags2)+2(pidhigh)+
		 * 8(securityfeatures)+2(reserved)+2(tid)+2(pidlow)+2(uid)+2(mid)
		 * = 32 bytes
		 *
		 * The parameters of an SMB_COM_WRITE_ANDX command account for
		 * 1(word_count)+1(and_x_command)+1(and_x_reserved)+2(and_x_offset)+
		 * 2(fid)+4(offset)+4(timeout)+2(write_mode)+2(remaining)+2(reserved)+
		 * 2(data_length)+2(data_offset)+4(offset_high)
		 * = 29 bytes
		 *
		 * The data part of an SMB_COM_WRITE_ANDX command account for
		 * 2(byte_count)+1(pad) = 3 bytes, not including
		 * the actual payload
		 *
		 * This leaves 'max_buffer_size' - 64 for the payload.
		 */

		if(f->server->server.protocol >= PROTOCOL_NT1)
			max_writex_size = max_buffer_size - 64;
		else
			max_writex_size = max_buffer_size - 60;

		if((f->server->server.capabilities & CAP_LARGE_WRITEX) != 0)
			max_writex_size = 65535;

		if(f->server->server.protocol < PROTOCOL_NT1 && !range_fits_u32(offset, len))
		{
			(*error_ptr) = EFBIG;
			result = -1;
			goto out;
		}

		D(("len = %ld, max_writex_size = %ld", len, max_writex_size));

		if(max_writex_size <= 0)
		{
			(*error_ptr) = EIO;
			result = -1;
			goto out;
		}

		do
		{
			n = min(len, max_writex_size);

			D(("writing %ld bytes; offset=%s, len=%ld", n, convert_quad_to_string(&position_quad), len));

			result = smb_proc_writex(&f->server->server, &f->dirent, &position_quad, n, data, error_ptr);
			result = checked_transfer_result(result, n, 1, error_ptr);
			if(result < 0)
				goto out;

			D(("number of bytes written = %ld", result));

			data += result;
			add_64_plus_32_to_64(&position_quad,result,&position_quad);
			len -= result;
			num_bytes_written += result;
		}
		while(len > 0);
	}
	else if ((f->server->server.capabilities & CAP_RAW_MODE) != 0)
	{
		S32 max_raw_size = min(f->server->server.max_raw_size, 65535U);
		S32 max_size_smb_com_write_raw;
		S32 first_packet_limit;
		QUAD position_quad = (*offset);
		S32 n;

		/* Try to send the maximum number of bytes with the two SMBwritebraw packets.
		 * This is how it breaks down:
		 *
		 * The message header accounts for
		 * 4(protocol)+1(command)+4(status)+1(flags)+2(flags2)+2(pidhigh)+
		 * 8(securityfeatures)+2(reserved)+2(tid)+2(pidlow)+2(uid)+2(mid)
		 * = 32 bytes
		 *
		 * The parameters of an SMB_COM_WRITE_RAW command account for
		 * 1(wordcount)+2(fid)+2(countofbytes)+2(reserved1)+4(offset)+
		 * 4(timeout)+2(writemode)+4(reserved2)+2(datalength)+
		 * 2(dataoffset)+4(offset high) = 29 bytes
		 *
		 * The data part of an SMB_COM_WRITE_RAW command accounts for
		 * 2(bytecount) = 2 bytes
		 *
		 * This leaves 'max_buffer_size' - 63 for the payload.
		 */
		first_packet_limit = min(max_buffer_size, 65535) - 63;
		max_size_smb_com_write_raw = max(max_buffer_size, max_raw_size) - 63;

		/* The initial request carries count - first_packet_limit bytes. */
		max_size_smb_com_write_raw = min(max_size_smb_com_write_raw, 2 * first_packet_limit);

		/* SMB_COM_WRITE_RAW cannot transmit more than 65535 bytes. */
		if(max_size_smb_com_write_raw > 65535)
			max_size_smb_com_write_raw = 65535;

		D(("len = %ld, max_size_smb_com_write_raw = %ld", len, max_size_smb_com_write_raw));

		if(min(max_size_smb_com_write_raw, max_raw_size) <= 0)
		{
			(*error_ptr) = EIO;
			result = -1;
			goto out;
		}

		do
		{
			n = min(len, max_size_smb_com_write_raw);

			if(n > max_raw_size)
				n = max_raw_size;

			ASSERT( n <= 65535 );

			result = smb_proc_write_raw (&f->server->server, &f->dirent, &position_quad, n, data, error_ptr);
			result = checked_transfer_result(result, n, 1, error_ptr);
			if(result < 0)
				goto out;

			data += result;
			add_64_plus_32_to_64(&position_quad,result,&position_quad);
			len -= result;
			num_bytes_written += result;
		}
		while(len > 0);
	}
	else
	{
		S32 max_size_smb_com_write, count;
		U32 position = offset->Low;

		/* Calculate the maximum number of bytes that could be transferred with
		 * a single SMBwrite packet...
		 *
		 * 'max_buffer_size' is the maximum size of a complete SMB message
		 * including the message header, the parameter and data blocks.
		 *
		 * The message header accounts for
		 * 4(protocol)+1(command)+4(status)+1(flags)+2(flags2)+2(pidhigh)+
		 * 8(securityfeatures)+2(reserved)+2(tid)+2(pidlow)+2(uid)+2(mid)
		 * = 32 bytes
		 *
		 * The parameters of an SMB_COM_WRITE command account for
		 * 1(wordcount)+2(fid)+2(countofbytestowrite)+4(writeoffsetinbytes)+
		 * 2(estimateofremainingbytestobewritten) = 11 bytes
		 *
		 * The data part of an SMB_COM_WRITE command account for
		 * 2(bytecount)+1(bufferformat)+2(datalength) = 5 bytes, not including
		 * the actual payload
		 *
		 * This leaves 'max_buffer_size' - 48 for the payload.
		 */
		/*max_size_smb_com_write = f->server->server.max_buffer_size - (SMB_HEADER_LEN + 5 * sizeof (word) + 5) - 4;*/
		max_size_smb_com_write = max_buffer_size - 48;

		/* SMB_COM_WRITE cannot transmit more than 65535 bytes. */
		if(max_size_smb_com_write > 65535)
			max_size_smb_com_write = 65535;

		D(("len = %ld, max_size_smb_com_write = %ld", len, max_size_smb_com_write));

		if(!range_fits_u32(offset, len))
		{
			(*error_ptr) = EFBIG;
			result = -1;
			goto out;
		}

		if(max_size_smb_com_write <= 0)
		{
			(*error_ptr) = EIO;
			result = -1;
			goto out;
		}

		do
		{
			count = min(len, max_size_smb_com_write);

			ASSERT( count <= 65535 );

			result = smb_proc_write (&f->server->server, &f->dirent, position, count, data, error_ptr);
			result = checked_transfer_result(result, count, 1, error_ptr);
			if (result < 0)
				goto out;

			len -= result;
			position += result;
			data += result;
			num_bytes_written += result;
		}
		while (len > 0);
	}

	D(("num_bytes_written=%ld", num_bytes_written));

	result = num_bytes_written;

 out:

	if (result < 0)
		f->attr_time = 0;

	/* Even if one write access failed, we may have succeeded
	 * at writing some data. Hence, we update the cached file
	 * size here and take note of the change made.
	 */
	if(num_bytes_written > 0)
	{
		QUAD size_quad;
		QUAD new_position_quad;

		/* This file was modified. */
		f->dirent.mtime = get_current_time();

		size_quad.Low	= f->dirent.size_low;
		size_quad.High	= f->dirent.size_high;

		add_64_plus_32_to_64(offset,num_bytes_written,&new_position_quad);

		if(compare_64_to_64(&new_position_quad,&size_quad) > 0)
		{
			f->dirent.size_low	= new_position_quad.Low;
			f->dirent.size_high	= new_position_quad.High;
		}

		if(result < 0)
			result = num_bytes_written;
	}

	return result;
}

/*****************************************************************************/

/* perform a single record-lock */
S32
smb1_lockrec (smb1_file_t *f, S64 offset, S64 len, S32 mode, S32 unlocked, S32 timeout, S32 * error_ptr)
{
	struct smb_lkrng *rec_lock = NULL;
	S32 result;

	result = make_open (f, open_need_fid, open_read_only, open_dont_truncate, error_ptr);
	if(result < 0)
		goto out;

	if (unlocked)
		mode |= 2;

	rec_lock = malloc (sizeof (*rec_lock));
	if (rec_lock == NULL)
	{
		(*error_ptr) = ENOMEM;

		result = -1;
		goto out;
	}

	memset(rec_lock, 0, sizeof(*rec_lock));

	rec_lock->offset = offset,
	rec_lock->len = len;

	result = smb_proc_lockingX (&f->server->server, &f->dirent, rec_lock, 1, mode, timeout, error_ptr);

 out:

	if(rec_lock != NULL)
		free (rec_lock);

	return(result);
}

/*****************************************************************************/

static void
copy_dirent_to_stat_data(smba_stat_t * data, const struct smb_dirent * dirent)
{
	ASSERT( data != NULL && dirent != NULL );

	data->is_dir							= (dirent->attr & SMB_FILE_ATTRIBUTE_DIRECTORY) != 0;
	data->is_read_only						= (dirent->attr & SMB_FILE_ATTRIBUTE_READONLY) != 0;
	data->is_hidden							= (dirent->attr & SMB_FILE_ATTRIBUTE_HIDDEN) != 0;
	data->is_system							= (dirent->attr & SMB_FILE_ATTRIBUTE_SYSTEM) != 0;
	data->was_changed_since_last_archive	= (dirent->attr & SMB_FILE_ATTRIBUTE_ARCHIVE) != 0;

	data->size_low	= dirent->size_low;
	data->size_high	= dirent->size_high;

	data->atime = dirent->atime;
	data->ctime = dirent->ctime;
	data->mtime = dirent->mtime;
}

/*****************************************************************************/

S32
smb1_getattr (smb1_file_t * f, smba_stat_t * data, S32 * error_ptr)
{
	S32 result;

	result = make_open (f, open_dont_need_fid, open_read_only, open_dont_truncate, error_ptr);
	if (result < 0)
		goto out;

	if (file_attributes_are_stale (f))
	{
		D(("file '%s' attributes %s",
			escape_name(f->dirent.complete_path),
			(f->attr_time == 0) ? "are not yet known" : "need to be updated"
		));

		if (!f->server->server.prefer_core_protocol && f->server->server.protocol >= PROTOCOL_LANMAN2)
		{
			SHOWMSG("using the LAN Manager 2.0 path query variant");

			if (f->dirent.opened)
				result = smb_query_path_information (&f->server->server, NULL, 0, f->dirent.fileid, &f->dirent, error_ptr);
			else
				result = smb_query_path_information (&f->server->server, f->dirent.complete_path, f->dirent.len, 0, &f->dirent, error_ptr);
		}
		else
		{
			SHOWMSG("using the legacy path query variant");

			if (f->dirent.opened && f->server->supports_E)
			{
				SHOWMSG("using smb_proc_getattrE");

				result = smb_proc_getattrE (&f->server->server, &f->dirent, error_ptr);
			}
			else
			{
				SHOWMSG("using smb_proc_getattr_core");

				result = smb_proc_getattr_core (&f->server->server, f->dirent.complete_path, f->dirent.len, &f->dirent, error_ptr);
			}
		}

		if (result < 0)
			goto out;

		f->attr_time = get_current_time();
	}

	copy_dirent_to_stat_data(data, &f->dirent);

 out:

	return(result);
}

/*****************************************************************************/

S32
smb1_setattr (smb1_file_t * f, const smba_stat_t * st, const QUAD * const size, S32 * error_ptr)
{
	BOOL times_changed = FALSE;
	S32 result = 0;
	U32 attrs;

	if(size != NULL && size->High != 0 &&
	   (f->server->server.prefer_core_protocol || f->server->server.protocol < PROTOCOL_LANMAN2))
	{
		(*error_ptr) = EFBIG;
		return(-1);
	}

	if (st != NULL)
	{
		if (st->atime != 0 && st->atime != (time_t)-1 && f->dirent.atime != st->atime)
		{
			D(("atime changed to %lu",st->atime));

			f->dirent.atime = st->atime;
			times_changed = TRUE;
		}

		if (st->ctime != 0 && st->ctime != (time_t)-1 && f->dirent.ctime != st->ctime)
		{
			D(("ctime changed to %lu",st->ctime));

			f->dirent.ctime = st->ctime;
			times_changed = TRUE;
		}

		if (st->mtime != 0 && st->mtime != (time_t)-1 && f->dirent.mtime != st->mtime)
		{
			D(("mtime changed to %lu",st->mtime));

			f->dirent.mtime = st->mtime;
			times_changed = TRUE;
		}

		attrs = f->dirent.attr;

		if (st->is_read_only)
			attrs |= SMB_FILE_ATTRIBUTE_READONLY;
		else
			attrs &= ~SMB_FILE_ATTRIBUTE_READONLY;

		if (st->was_changed_since_last_archive)
			attrs |= SMB_FILE_ATTRIBUTE_ARCHIVE;
		else
			attrs &= ~SMB_FILE_ATTRIBUTE_ARCHIVE;

		if(f->dirent.attr != attrs)
		{
			f->dirent.attr = attrs;
			f->attr_dirty = TRUE;
		}

		if(f->attr_dirty || times_changed)
		{
			result = write_attr (f, error_ptr);
			if (result < 0)
				goto out;

			f->attr_time = get_current_time();
		}
	}

	if (size != NULL && (size->Low != f->dirent.size_low || size->High != f->dirent.size_high))
	{
		result = make_open (f, open_need_fid, open_writable, open_dont_truncate, error_ptr);
		if(result < 0)
			goto out;

		if(!f->server->server.prefer_core_protocol && f->server->server.protocol >= PROTOCOL_LANMAN2)
		{
			SHOWMSG("using the LAN Manager 2.0 trunc variant");

			result = smb_set_file_information (&f->server->server, &f->dirent, size, error_ptr);
		}
		else
		{
			SHOWMSG("using the legacy trunc variant (which cannot truncate files)");

			result = smb_proc_trunc (&f->server->server, &f->dirent, size->Low, error_ptr);
		}

		if(result < 0)
			goto out;

		f->dirent.size_low	= size->Low;
		f->dirent.size_high	= size->High;
	}

 out:

	return(result);
}

/*****************************************************************************/

S32
smb1_readdir (smb1_file_t * f, S32 offs, S32 restart, PTR callback_data, smba_callback_t callback, S32 * eof_ptr, S32 * error_ptr)
{
	const struct smb_dirent * dirent;
	S32 cache_index;
	S32 position;
	S32 eof = FALSE;
	S32 num_entries;
	smba_stat_t data;
	S32 result;

	if(eof_ptr != NULL)
		(*eof_ptr) = FALSE;

	if(!restart && offs < 0)
	{
		(*error_ptr) = EINVAL;
		return(-1);
	}

	position = restart ? 0 : offs;

	result = make_open (f, open_dont_need_fid, open_read_only, open_dont_truncate, error_ptr);
	if (result < 0)
		goto out;

	/* Get a cache for this directory unless we already have one. */
	if (f->dircache == NULL)
	{
		S32 num_directory_caches_in_use = 0;
		S32 num_directory_caches_total = 0;
		S32 sid;
		dircache_t * dircache;

		for(dircache = (dircache_t *)f->server->dircache_list.mlh_Head ;
			dircache->min_node.mln_Succ != NULL ;
			dircache = (dircache_t *)dircache->min_node.mln_Succ)
		{
			if(dircache->cache_for != NULL)
				num_directory_caches_in_use++;

			num_directory_caches_total++;
		}

		D(("number of directory caches in use = %ld (of %ld)", num_directory_caches_in_use, num_directory_caches_total));

		/* Grab the least recently used cache table entry, which
		 * should sit at the end of the list.
		 */
		dircache = (dircache_t *)f->server->dircache_list.mlh_TailPred;

		/* Is the cache currently in use? */
		if (dircache->cache_for != NULL)
		{
			D(("stealing cache from '%s'", escape_name(dircache->cache_for->dirent.complete_path)));

			/* Steal the cache from the other directory? */
			dircache->cache_for->dircache = NULL;
		}

		sid = dircache->sid != -1 ? dircache->sid : dircache->close_sid;
		reset_dircache(dircache);
		dircache->close_sid = sid;

		dircache->cache_for = f;
		f->dircache = dircache;
	}
	else if (restart || position < f->dircache->cache_base)
	{
		S32 sid;

		D(("refilling cache for '%s'", escape_name(f->dircache->cache_for->dirent.complete_path)));

		sid = f->dircache->sid != -1 ? f->dircache->sid : f->dircache->close_sid;

		reset_dircache(f->dircache);

		f->dircache->close_sid = sid;
	}

	/* Make sure that the cache is not easily stolen. */
	if (f->server->dircache_list.mlh_Head != &f->dircache->min_node)
	{
		Remove((struct Node *)f->dircache);
		AddHead((struct List *)&f->server->dircache_list, (struct Node *)f->dircache);
	}

	while(TRUE)
	{
		cache_index = position - f->dircache->cache_base;

		/* Refill until the requested absolute entry lies in this cache. */
		if(cache_index >= f->dircache->cache_used)
		{
			if(f->dircache->eof)
			{
				SHOWMSG("no further directory entries are available");

				eof = TRUE;
				break;
			}

			SHOWMSG("filling the directory cache");

			/* Start over and read the next entries. */
			f->dircache->cache_base += f->dircache->cache_used;
			f->dircache->cache_used = 0;

			/* Try to read as many entries as will fit into
			 * the cache.
			 */
			num_entries = smb_proc_readdir (&f->server->server, f->dirent.complete_path, f->dircache, &eof, error_ptr);
			if (num_entries < 0)
			{
				result = num_entries;
				goto out;
			}

			D(("cachefill returned %ld entries", num_entries));

			/* The cache may have been invalidated because an error
			 * occurred (e.g. server connection was terminated), or if
			 * the cache size was changed.
			 */
			if (f->dircache == NULL || !f->dircache->is_valid)
			{
				SHOWMSG("dircache was invalidated, bailing out!");

				(*error_ptr) = ENOENT;

				result = -1;
				goto out;
			}

			f->dircache->eof = eof;

			if(eof)
				SHOWMSG("no further directory entries are available");

			if(num_entries == 0)
				break;

			continue;
		}

		if(position == INT32_MAX)
		{
			(*error_ptr) = EOVERFLOW;
			result = -1;
			goto out;
		}

		/* Will this be the last directory entry to be processed? */
		eof = (f->dircache->eof && cache_index+1 == f->dircache->cache_used);

		dirent = &f->dircache->cache[cache_index];

		D(("delivering '%s', cache index=%ld, last entry=%s, total entries read so far = %ld",
			escape_name(dirent->complete_path),
			cache_index,
			eof ? "yes" : "no",
			f->dircache->num_entries_read
		));

		copy_dirent_to_stat_data(&data, dirent);

		if ((*callback) (callback_data, position, position+1, dirent->complete_path, eof, &data))
			break;

		position++;

		f->dircache->num_entries_read++;
	}

	result = 0;

 out:

	if(eof && eof_ptr != NULL)
		(*eof_ptr) = TRUE;

	return(result);
}

/*****************************************************************************/

static STR
allocate_path_name(const smb1_file_t * dir, CONST_STR name, size_t * path_name_len_ptr)
{
	size_t dir_len = dir->dirent.len;
	STR path;
	size_t len;

	len = strlen(name);

	path = malloc (dir_len + 1 + len + 1);
	if(path != NULL)
	{
		memcpy (path, dir->dirent.complete_path, dir_len);
		path[dir_len++] = '\\';
		memcpy(&path[dir_len], name, len+1); /* length includes terminating NUL character */

		ASSERT( path_name_len_ptr != NULL );

		(*path_name_len_ptr) = dir_len + len;
	}

	return(path);
}

/*****************************************************************************/

S32
smb1_create (smb1_file_t * dir, CONST_STR name, S32 truncate, S32 * error_ptr)
{
	struct smb_dirent entry;
	S32 ignored_error;
	STR path = NULL;
	size_t path_len = 0;
	S32 result;

	result = make_open (dir, open_dont_need_fid, open_read_only, open_dont_truncate, error_ptr);
	if (result < 0)
		goto out;

	memset (&entry, 0, sizeof (entry));

	entry.atime = entry.mtime = entry.ctime = get_current_time();

	path = allocate_path_name(dir, name, &path_len);
	if(path == NULL)
	{
		(*error_ptr) = ENOMEM;

		result = -1;
		goto out;
	}

	if (!dir->server->server.prefer_core_protocol && dir->server->server.protocol >= PROTOCOL_LANMAN2)
	{
		SHOWMSG("using the LAN Manager 2.0 creat variant");

		result = smb_proc_open (&dir->server->server, path, path_len, open_writable, truncate, &entry, error_ptr);
		if(result < 0)
			goto out;
	}
	else
	{
		SHOWMSG("using the legacy creat variant");

		result = smb_proc_create (&dir->server->server, path, path_len, &entry, error_ptr);
		if(result < 0)
			goto out;
	}

	/* Close the file again, we don't really need it right now.
	 * Don't change the modification time.
	 */
	smb_proc_close(&dir->server->server,entry.fileid,-1,&ignored_error);

 out:

	if(path != NULL)
		free (path);

	return(result);
}

/*****************************************************************************/

S32
smb1_mkdir (smb1_file_t * dir, CONST_STR name, S32 * error_ptr)
{
	STR path = NULL;
	size_t path_len = 0;
	S32 result;

	result = make_open (dir, open_dont_need_fid, open_read_only, open_dont_truncate, error_ptr);
	if (result < 0)
		goto out;

	path = allocate_path_name(dir, name, &path_len);
	if(path == NULL)
	{
		(*error_ptr) = ENOMEM;

		result = -1;
		goto out;
	}

	result = smb_proc_mkdir (&dir->server->server, path, path_len, error_ptr);
	if(result < 0)
		goto out;

 out:

	if(path != NULL)
		free (path);

	return(result);
}

/*****************************************************************************/

/* Mark a file/directory as no longer valid, closing it if necessary. */
static S32
invalidate_smba_file(smb1_server_t * s, smb1_file_t *f, CONST_STR path, S32 * error_ptr)
{
	S32 result = 0;

	(void)path;

	if (f->dirent.opened)
	{
		/* Don't change the modification time. */
		result = smb_proc_close (&s->server, f->dirent.fileid, -1, error_ptr);
		if(result < 0)
		{
			D(("closing '%s' with file id %ld failed", escape_name(path), f->dirent.fileid));
			goto out;
		}

		f->dirent.opened = FALSE;
	}

	f->is_valid = FALSE;

 out:

	return(result);
}

/*****************************************************************************/

static S32
close_path (smb1_server_t * s, CONST_STR path, S32 * error_ptr)
{
	S32 result = 0;
	smb1_file_t *p;

	#ifndef USE_SPLAY_TREE
	{
		for (p = (smb1_file_t *)s->open_files.mlh_Head;
			p->node.mln_Succ != NULL;
			p = (smb1_file_t *)p->node.mln_Succ)
		{
			if (p->is_valid && compare_names(p->dirent.complete_path, path) == SAME)
			{
				result = invalidate_smba_file(s, p, path, error_ptr);
				if(result < 0)
					break;
			}
		}
	}
	#else
	{
		struct splay_node * sn;

		/* Find all files which match the same path name. */
		sn = splay_tree_find(&s->open_file_name_tree, (splay_key_t)path);
		if(sn != NULL)
		{
			/* Walk through all the files, marking them as no longer
			 * valid and closing them, if necessary. Note that we
			 * do not remove them from the list of open files, we just
			 * mark them for reopening later, if needed.
			 */
			for((void)NULL ; sn != NULL ; sn = sn->sn_next)
			{
				p = sn->sn_userdata;

				if (p->is_valid)
				{
					result = invalidate_smba_file(s, p, path, error_ptr);
					if(result < 0)
						break;
				}
			}
		}
	}
	#endif /* USE_SPLAY_TREE */

	return(result);
}

/*****************************************************************************/

S32
smb1_remove (smb1_server_t * s, CONST_STR path, S32 * error_ptr)
{
	S32 result;

	result = close_path (s, path, error_ptr);
	if(result < 0)
		goto out;

	result = smb_proc_unlink (&s->server, path, strlen (path), error_ptr);
	if(result < 0)
		goto out;

 out:

	return result;
}

/*****************************************************************************/

S32
smb1_rmdir (smb1_server_t * s, CONST_STR path, S32 * error_ptr)
{
	S32 result;

	result = close_path (s, path, error_ptr);
	if(result < 0)
		goto out;

	result = smb_proc_rmdir (&s->server, path, strlen (path), error_ptr);
	if(result < 0)
		goto out;

 out:

	return result;
}

/*****************************************************************************/

S32
smb1_rename (smb1_server_t * s, CONST_STR from, CONST_STR to, S32 * error_ptr)
{
	S32 result;

	result = close_path (s, from, error_ptr);
	if(result < 0)
		goto out;

	result = smb_proc_mv (&s->server, from, strlen (from), to, strlen (to), error_ptr);
	if(result < 0)
		goto out;

 out:

	return(result);
}

/*****************************************************************************/

/* InfoData exposes signed 32-bit block counts in 512-byte units. */
static S32
amigados_block_count(U64 units, U64 unit_size)
{
	if(units > ((U64)INT32_MAX * 512) / unit_size)
		return(INT32_MAX);

	return((S32)(units * unit_size / 512));
}

S32
smb1_statfs (smb1_server_t *s, S32 *blocks, S32 *used, S32 *error_ptr)
{
	struct smb_dskattr dskattr;
	U64 unit_size;
	U64 free_units;
	S32 result;

	result = smb_proc_dskattr(&s->server, &dskattr, error_ptr);
	if(result < 0)
		return(result);

	unit_size = (U64)dskattr.blocksize * dskattr.allocblocks;
	if(unit_size == 0)
		unit_size = 512;

	free_units = min(dskattr.free, dskattr.total);
	*blocks = amigados_block_count(dskattr.total, unit_size);
	*used = amigados_block_count(dskattr.total - free_units, unit_size);

	return(result);
}

/*****************************************************************************/

void
smba_invalidate_all_inodes (smb1_server_t * server)
{
	dircache_t * dircache;
	smb1_file_t *f;

	ENTER();

	ASSERT( server != NULL );

	for(dircache = (dircache_t *)server->dircache_list.mlh_Head ;
	    dircache->min_node.mln_Succ != NULL ;
	    dircache = (dircache_t *)dircache->min_node.mln_Succ)
	{
		invalidate_dircache(dircache);
	}

	for (f = (smb1_file_t *)server->open_files.mlh_Head;
	     f->node.mln_Succ != NULL;
	     f = (smb1_file_t *)f->node.mln_Succ)
	{
		f->dirent.opened	= FALSE;
		f->is_valid			= FALSE;
	}

	LEAVE();
}

/*****************************************************************************/

S32
smb1_get_dircache_size(struct smb1_server * server)
{
	const dircache_t * dircache = (dircache_t *)server->dircache_list.mlh_Head;
	S32 result;

	result = dircache->cache_size;

	return(result);
}

/*****************************************************************************/

S32
smb1_change_dircache_size(struct smb1_server * server, S32 cache_size)
{
	const dircache_t * old_dircache = (dircache_t *)server->dircache_list.mlh_Head;
	struct List new_dircache_list;
	dircache_t * dircache;
	S32 result;
	S32 i;

	ENTER();

	NewList(&new_dircache_list);

	result = old_dircache->cache_size;

	/* We have to have a minimum cache size. */
	if (cache_size < 10)
		cache_size = 10;

	/* Don't do anything if the cache size has not changed. */
	if (cache_size == old_dircache->cache_size)
		goto out;

	/* Allocate a new cache. */
	for(i = 0 ; i < server->dircache_list_size ; i++)
	{
		dircache = allocate_dircache(cache_size);
		if(dircache == NULL)
			goto out;

		AddTail(&new_dircache_list, (struct Node *)dircache);
	}

	/* Detach live owners before releasing the old cache. */
	while((dircache = (dircache_t *)RemHead((struct List *)&server->dircache_list)) != NULL)
	{
		invalidate_dircache(dircache);
		free_dircache(dircache);
	}

	/* Put the new cache in place of the old cache. */
	while((dircache = (dircache_t *)RemHead(&new_dircache_list)) != NULL)
		AddTail((struct List *)&server->dircache_list, (struct Node *)dircache);

	result = cache_size;

 out:

	/* If allocating the new cache failed, clean up after
	 * the cache entries which we succeeded in creating.
	 */
	while((dircache = (dircache_t *)RemHead(&new_dircache_list)) != NULL)
		free_dircache(dircache);

	RETURN(result);
	return(result);
}

/*****************************************************************************/

static S32
extract_service (
	CONST_STR	service,
	STR			server,
	size_t			server_size,
	STR			tcp_service_name,
	size_t			tcp_service_name_size,
	STR			share,
	size_t			share_size,
	S32 *			error_ptr)
{
	STR share_start;
	STR root_start;
	STR complete_service;
	STR service_copy = NULL;
	STR service_name;
	S32 result = -1;

	if (strlen (service) < 4)
	{
		report_error("Service name '%s' is too short.",service);

		(*error_ptr) = EINVAL;

		goto out;
	}

	if (service[0] != '/')
	{
		report_error("Service name '%s' must begin with '/'.",service);

		(*error_ptr) = EINVAL;

		goto out;
	}

	service_copy = malloc(strlen(service)+1);
	if(service_copy == NULL)
	{
		report_error("Not enough memory.");

		(*error_ptr) = ENOMEM;

		goto out;
	}

	strcpy (service_copy, service);

	complete_service = service_copy;

	while (complete_service[0] == '/')
		complete_service++;

	share_start = strchr (complete_service, '/');
	if (share_start == NULL)
	{
		report_error("Share name '%s' must contain a '/'.",complete_service);

		(*error_ptr) = EINVAL;

		goto out;
	}

	(*share_start++) = '\0';
	root_start = strchr (share_start, '/');

	if (root_start != NULL)
		(*root_start) = '\0';

	/* Check if there's a port number encoded in the service name. */
	service_name = strchr(complete_service,':');
	if(service_name != NULL)
	{
		size_t len;

		/* Cut off the TCP service name, but remember where
		 * the name starts.
		 */
		(*service_name++) = '\0';

		/* Skip leading and trailing blank spaces, just to be safe. */
		while((*service_name) == ' ')
			service_name++;

		len = strlen(service_name);
		while(len > 0 && service_name[len-1] == ' ')
			len--;

		service_name[len] = '\0';

		if(len >= tcp_service_name_size)
		{
			report_error("TCP service name/port number is too long in '%s' (%ld characters are possible).",service_name,tcp_service_name_size-1);

			(*error_ptr) = EINVAL;

			goto out;
		}
	}

	if (strlen (complete_service) >= server_size)
	{
		report_error("Server name is too long in '%s' (%ld characters are possible).",service,server_size-1);

		(*error_ptr) = ENAMETOOLONG;

		goto out;
	}

	if (strlen (share_start) >= share_size)
	{
		report_error("Share name is too long in '%s' (%ld characters are possible).",service,share_size-1);

		(*error_ptr) = ENAMETOOLONG;

		goto out;
	}

	if(complete_service[0] == '\0' || share_start[0] == '\0')
	{
		report_error("Service name '%s' must contain a server and a share.",service);
		(*error_ptr) = EINVAL;
		goto out;
	}

	strlcpy (server, complete_service, server_size);
	strlcpy (share, share_start, share_size);
	strlcpy (tcp_service_name, service_name != NULL ? service_name : "", tcp_service_name_size);

	result = 0;

 out:

	if(service_copy != NULL)
		free(service_copy);

	return(result);
}

/*****************************************************************************/

S32
smba_start(
	CONST_STR		service,
	CONST_STR		opt_workgroup,
	CONST_STR		opt_username,
	CONST_STR		opt_password,
	CONST_STR		opt_clientname,
	CONST_STR		opt_servername,
	S32					opt_cachesize,
	S32					opt_cache_tables,
	S32					opt_max_transmit,
	S32					opt_timeout,
	S32					opt_raw_smb,
	S32					opt_unicode,
	S32					opt_prefer_core_protocol,
	S32					opt_case_sensitive,
	S32					opt_session_setup_delay_unicode,
	S32					opt_write_behind,
	S32					opt_smb_request_write_threshold,
	S32					opt_smb_request_read_threshold,
	S32					opt_scatter_gather,
	S32					opt_tcp_no_delay,
	S32					opt_socket_receive_buffer_size,
	S32					opt_socket_send_buffer_size,
	S32 *				error_ptr,

	smba_connect_parameters_t *
						smba_connect_par,
	smba_server_t **	smba_server_ptr)
{
	smba_connect_parameters_t par;
	smb1_server_t *the_server = NULL;
	S32 i;
	struct hostent *h;
	S32 use_extended = 0;
	char server_name[17], client_name[17]; /* Maximum length appears to be 16 characters for NetBIOS */
	char username[64], password[64];
	char workgroup[64]; /* Maximum length appears to be 15 characters */
	char server[sizeof(par.server_ipname)], share[sizeof(par.service)], tcp_service_name[40];
	struct sockaddr_in server_ip_address;
	S32 result = -1;
	S32 smb_error_class;
	S32 smb_error;

	ASSERT( error_ptr != NULL );

	(*error_ptr) = smb_error_class = smb_error = 0;
	(*smba_server_ptr) = NULL;
	(*username) = (*password) = (*server_name) = (*client_name) = '\0';

	if(extract_service (service, server, sizeof(server), tcp_service_name, sizeof(tcp_service_name), share, sizeof(share), error_ptr) < 0)
		goto out;

	/* Use the workgroup name provided? */
	if (opt_workgroup != NULL)
	{
		strlcpy (workgroup, opt_workgroup, sizeof(workgroup));
		string_toupper (workgroup);
	}
	/* Use the default workgroup name instead. */
	else
	{
		strlcpy (workgroup, "WORKGROUP", sizeof(workgroup));
	}

	memset(&server_ip_address,0,sizeof(server_ip_address));
	server_ip_address.sin_family = AF_INET;

	server_ip_address.sin_addr.s_addr = inet_addr (server);
	if (server_ip_address.sin_addr.s_addr == INADDR_NONE) /* name was given, not numeric */
	{
		STR dot;
		S32 lookup_error;

		D(("server name is '%s'", server));

		h_errno = 0;

		h = gethostbyname (server);

		lookup_error = h_errno;

		if (h != NULL && h->h_addrtype == AF_INET &&
		    h->h_length == (int)sizeof(server_ip_address.sin_addr) &&
		    h->h_addr_list != NULL && h->h_addr != NULL)
		{
			memcpy(&server_ip_address.sin_addr,h->h_addr,sizeof(server_ip_address.sin_addr));
		}
		else if (strlen(server) > 16 || BroadcastNameQuery(server,"",(U8 *)&server_ip_address.sin_addr) != 0)
		{
			if(lookup_error == 0)
				report_error("Could not look up network address of '%s' (%ld, %s).",server,errno,posix_strerror(errno));
			else
				report_error("Could not look up network address of '%s' (%ld, %s).",server,lookup_error,host_strerror(lookup_error));

			(*error_ptr) = ENOENT;
			goto out;
		}

		D(("server network address found (%s)", Inet_NtoA(server_ip_address.sin_addr.s_addr)));

		/* No workgroup given? Ask the server... */
		if(opt_workgroup == NULL)
		{
			char workgroup_name[16];

			if(SendNetBIOSStatusQuery(server_ip_address,NULL,0,workgroup_name,sizeof(workgroup_name)) == 0)
			{
				if(workgroup_name[0] != '\0')
					strlcpy (workgroup, workgroup_name, sizeof(workgroup));
			}
		}

		/* Remember the server name, retaining only the
		 * host name.
		 */
		strlcpy (server_name, server, sizeof(server_name));

		dot = strchr(server_name,'.');
		if(dot != NULL)
			(*dot) = '\0';
	}
	else
	{
		char host_name[MAXHOSTNAMELEN+1];
		char workgroup_name[16];
		CONST_STR name;

		D(("server network address is %s", server));

		/* Ask the server about its name and its workgroup. We need to
		 * know the name to continue, and the workgroup name may
		 * be useful, too.
		 */
		if(SendNetBIOSStatusQuery(server_ip_address,server_name,sizeof(server_name),workgroup_name,sizeof(workgroup_name)) == 0 && server_name[0] != '\0')
		{
			D(("server %s provided its own name '%s', with workgroup '%s'",Inet_NtoA(server_ip_address.sin_addr.s_addr),server_name,workgroup_name));

			/* No workgroup given? Use what the server told us... */
			if(opt_workgroup == NULL && workgroup_name[0] != '\0')
				strlcpy (workgroup, workgroup_name, sizeof(workgroup));
		}
		else
		{
			h_errno = 0;

			h = gethostbyaddr ((STR) &server_ip_address.sin_addr.s_addr, sizeof (server_ip_address.sin_addr.s_addr), server_ip_address.sin_family);
			if (h == NULL)
			{
				if(h_errno == 0)
				{
					report_error("Could not look up name of server with network address %s (%ld, %s).",server,errno,posix_strerror(errno));

					if(errno != 0)
						(*error_ptr) = errno;
					else
						(*error_ptr) = ENOENT;
				}
				else
				{
					report_error("Could not look up name of server with network address %s (%ld, %s).",server,h_errno,host_strerror(h_errno));
					(*error_ptr) = ENOENT;
				}

				goto out;
			}

			name = h->h_name;

			D(("server host name found (%s)",name));

			/* Brian Willette: Now we will set the server name to the DNS
			 * hostname, hopefully this will be the same as the NetBIOS name for
			 * the server.
			 *
			 * We do this because the user supplied no hostname, and we
			 * need one for NetBIOS, this is the best guess choice we have
			 * NOTE: If the names are different between DNS and NetBIOS on
			 * the windows side, the user MUST use the -s option.
			 */
			for (i = 0; i < MAXHOSTNAMELEN && name[i] != '.' && name[i] != '\0' ; i++)
				host_name[i] = name[i];

			host_name[i] = '\0';

			/* Make sure the hostname is 16 characters in size, of less (for NetBIOS) */
			if (!opt_raw_smb && strlen (host_name) > 16)
			{
				report_error("Server name '%s' is too long (%ld characters are possible).", host_name, 16);

				(*error_ptr) = ENAMETOOLONG;
				goto out;
			}

			strlcpy (server_name, host_name, sizeof(server_name));
		}
	}

	if(opt_password != NULL)
	{
		if(strlen(opt_password) >= sizeof(password))
		{
			report_error("Password is too long (%ld characters are possible).", sizeof(password)-1);

			(*error_ptr) = ENAMETOOLONG;
			goto out;
		}

		strlcpy(password,opt_password,sizeof(password));
	}

	if(opt_username != NULL && strlen(opt_username) >= sizeof(username))
	{
		report_error("User name '%s' is too long (%ld characters are possible).", opt_username,sizeof(username)-1);

		(*error_ptr) = ENAMETOOLONG;
		goto out;
	}

	if(opt_username != NULL)
		strlcpy(username,opt_username,sizeof(username));

	if(opt_servername != NULL)
	{
		if (!opt_raw_smb && strlen (opt_servername) > 16)
		{
			report_error("Server name '%s' is too long (%ld characters are possible).", opt_servername,16);

			(*error_ptr) = ENAMETOOLONG;
			goto out;
		}

		strlcpy (server_name, opt_servername, sizeof(server_name));
	}

	if(opt_clientname != NULL)
	{
		if (!opt_raw_smb && strlen (opt_clientname) > 16)
		{
			report_error("Client name '%s' is too long (%ld characters are possible).", opt_clientname,16);

			(*error_ptr) = ENAMETOOLONG;
			goto out;
		}

		strlcpy (client_name, opt_clientname, sizeof(client_name));
	}

	if(opt_cachesize < 1)
		opt_cachesize = DIRCACHE_SIZE;
	else if (opt_cachesize < 10)
		opt_cachesize = 10;

	strlcpy(par.server_ipname,server,sizeof(par.server_ipname));
	par.server_name = server_name;
	par.client_name = client_name;

	strlcpy(par.service,share,sizeof(par.service));
	par.username = username;
	par.password = password;

	D(("server name = '%s', client name = '%s', workgroup name = '%s', user name = '%s'",
		server_name, client_name, workgroup, username));

	if(smba_connect (
		&par,
		server_ip_address,
		tcp_service_name,
		use_extended,
		workgroup,
		opt_cachesize,
		opt_cache_tables,
		opt_max_transmit,
		opt_timeout,
		opt_raw_smb,
		opt_unicode,
		opt_prefer_core_protocol,
		opt_case_sensitive,
		opt_session_setup_delay_unicode,
		opt_write_behind,
		opt_smb_request_write_threshold,
		opt_smb_request_read_threshold,
		opt_scatter_gather,
		opt_tcp_no_delay,
		opt_socket_receive_buffer_size,
		opt_socket_send_buffer_size,
		error_ptr,
		&smb_error_class,
		&smb_error,
		&the_server) < 0)
	{
		if((*error_ptr) == error_check_smb_error)
		{
			STR smb_class_name;
			STR smb_code_text;

			smb_translate_error_class_and_code(smb_error_class,smb_error,&smb_class_name,&smb_code_text);

			report_error("Could not connect to server '%s' (%ld/%ld, %s/%s).",
				server,smb_error_class,smb_error,smb_class_name,smb_code_text);
		}
		else if ( *error_ptr == error_unsupported_dialect )
		{
			report_error ( "Server '%s' rejected SMB1 negotiation (%ld, unsupported dialect).", server, *error_ptr );

#ifdef SMBFS_HAVE_SMB2
			report_error ( "Use PROTOCOL=SMB2 for an SMB 2.0.2 or 2.1 server." );
#endif
		}
		else if ( ( *error_ptr == ETIMEDOUT ) || ( *error_ptr == EWOULDBLOCK ) )
		{
			report_error ( "Connection to server '%s' timed out after %ld seconds.", server, SMB_STARTUP_RETRY_SECONDS );
		}
		else
		{
			report_error("Could not connect to server '%s' (%ld, %s).",
				server,(*error_ptr),posix_strerror(*error_ptr));
		}

		goto out;
	}

	if(smba_connect_par != NULL)
	{
		par.server_name = the_server->server.mount_data.server_name;
		par.client_name = the_server->server.mount_data.client_name;
		par.username = the_server->server.mount_data.username;
		par.password = the_server->server.mount_data.password;

		(*smba_connect_par) = par;
	}

	the_server->backend.operations = &smb1_operations;
	(*smba_server_ptr) = &the_server->backend;

	result = 0;

 out:

	return(result);
}


// --

S32
smb1_uses_unicode ( const smb1_server_t * server )
{
	return ( server->server.unicode_enabled );
}

// --

S32
smb1_is_directory ( const smb1_file_t * file )
{
	return ( ( file->dirent.attr & SMB_FILE_ATTRIBUTE_DIRECTORY ) != 0 );
}

// --

S32
smb1_flush ( smb1_server_t * server, S32 * error_ptr )
{
	return ( smb_proc_flush ( &server->server, error_ptr ) );
}

// --

S32
smb1_error_to_errno ( const smb1_server_t * server, S32 error )
{
	if ( error == error_check_smb_error )
	{
		return ( smb_errno ( server->server.rcls, server->server.err ) );
	}

	return ( error );
}

// --

S32
smba_error_to_ioerr ( S32 error )
{
	static const S32 map[][2] =
	{
		{ error_invalid_netbios_session, ERROR_BUFFER_OVERFLOW },
		{ error_message_exceeds_buffer_size, ERROR_BUFFER_OVERFLOW },
		{ error_invalid_buffer_format, ERROR_BAD_NUMBER },
		{ error_data_exceeds_buffer_size, ERROR_BUFFER_OVERFLOW },
		{ error_invalid_parameter_size, ERROR_BAD_NUMBER },
		{ error_server_setup_incomplete, ERROR_INVALID_COMPONENT_NAME },
		{ error_server_connection_invalid, ERROR_INVALID_COMPONENT_NAME },
		{ error_smb_message_signature_missing, ERROR_BAD_STREAM_NAME },
		{ error_smb_message_too_short, ERROR_BAD_STREAM_NAME },
		{ error_smb_message_invalid_command, ERROR_BAD_STREAM_NAME },
		{ error_smb_message_invalid_word_count, ERROR_BAD_STREAM_NAME },
		{ error_smb_message_invalid_byte_count, ERROR_BAD_STREAM_NAME },
		{ error_looping_in_find_next, ERROR_TOO_MANY_LEVELS },
		{ error_invalid_directory_size, ERROR_BAD_NUMBER },
		{ error_session_request_failed, ERROR_INVALID_COMPONENT_NAME },
		{ error_unsupported_dialect, ERROR_BAD_NUMBER },
		{ -1, ERROR_ACTION_NOT_KNOWN }
	};

	if ( error < error_end_of_file )
	{
		return ( ERROR_ACTION_NOT_KNOWN );
	}

	for ( S32 i = 0; map[i][0] != -1; i++ )
	{
		if ( map[i][0] == error )
		{
			return ( map[i][1] );
		}
	}

	return ( ERROR_ACTION_NOT_KNOWN );
}

// --

STR
smba_error_text ( S32 error )
{
	static const struct
	{
		S32		  code;
		CONST_STR message;
	} messages[] = { { error_end_of_file, "end of file" },
					 { error_invalid_netbios_session, "invalid NetBIOS session" },
					 { error_message_exceeds_buffer_size, "message exceeds buffer size" },
					 { error_invalid_buffer_format, "invalid buffer format" },
					 { error_data_exceeds_buffer_size, "data exceeds buffer size" },
					 { error_invalid_parameter_size, "invalid parameter size" },
					 { error_check_smb_error, "check SMB error class and code" },
					 { error_server_setup_incomplete, "server setup incomplete" },
					 { error_server_connection_invalid, "server connection invalid" },
					 { error_smb_message_signature_missing, "SMB message signature missing" },
					 { error_smb_message_too_short, "SMB message too short" },
					 { error_smb_message_invalid_command, "SMB message invalid command" },
					 { error_smb_message_invalid_word_count, "SMB message invalid word count" },
					 { error_smb_message_invalid_byte_count, "SMB message invalid byte count" },
					 { error_looping_in_find_next, "looping in find_next" },
					 { error_invalid_directory_size, "invalid directory size" },
					 { error_session_request_failed, "session request failed" },
					 { error_unsupported_dialect, "unsupported dialect" },
					 { -1, NULL } };

	if ( error < error_end_of_file )
	{
		return ( NULL );
	}

	for ( S32 i = 0; messages[i].code != -1; i++ )
	{
		if ( messages[i].code == error )
		{
			return ( (STR)messages[i].message );
		}
	}

	return ( "" );
}

// --

/* The SMB1 open-file list stores the MinNode at the start of each file. */
static smb1_file_t *
file_from_backend ( const smba_file_t * file )
{
	return ( file ? (smb1_file_t *)( (const U8 *)file - offsetof ( smb1_file_t, backend ) ) : NULL );
}

// --

static void
backend_disconnect ( smba_server_t *server )
{
	smb1_disconnect ( (smb1_server_t *)server );
}

// --

static S32
backend_open ( smba_server_t *s, CONST_STR name, S32 writable, S32 truncate_file, smba_file_t **file, S32 *error_ptr )
{
	smb1_file_t *opened;
	S32 result;

	*file = NULL;

	result = smb1_open ( (smb1_server_t *)s, name, writable, truncate_file, &opened, error_ptr );

	if ( result >= 0 )
	{
		opened->backend.operations = &smb1_operations;
		*file = &opened->backend;
	}

	return ( result );
}

// --

static void
backend_close ( smba_server_t *s, smba_file_t *f )
{
	smb1_close ( (smb1_server_t *)s, file_from_backend ( f ) );
}

// --

static S32
backend_read ( smba_file_t *f, U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr )
{
	return ( smb1_read ( file_from_backend ( f ), data, len, offset, error_ptr ) );
}

// --

static S32
backend_write ( smba_file_t *f, const U8 *data, S32 len, const QUAD *const offset, S32 *error_ptr )
{
	return ( smb1_write ( file_from_backend ( f ), data, len, offset, error_ptr ) );
}

// --

static S32
backend_lockrec ( smba_file_t *f, S64 offset, S64 len, S32 mode, S32 unlocked, S32 timeout, S32 *error_ptr )
{
	return ( smb1_lockrec ( file_from_backend ( f ), offset, len, mode, unlocked, timeout, error_ptr ) );
}

// --

static S32
backend_getattr ( smba_file_t *f, smba_stat_t *data, S32 *error_ptr )
{
	return ( smb1_getattr ( file_from_backend ( f ), data, error_ptr ) );
}

// --

static S32
backend_setattr ( smba_file_t *f, const smba_stat_t *data, const QUAD *const size, S32 *error_ptr )
{
	return ( smb1_setattr ( file_from_backend ( f ), data, size, error_ptr ) );
}

// --

static S32
backend_readdir ( smba_file_t *f, S32 offs, S32 restart, PTR callback_data, smba_callback_t callback, S32 *eof_ptr, S32 *error_ptr )
{
	return ( smb1_readdir ( file_from_backend ( f ), offs, restart, callback_data, callback, eof_ptr, error_ptr ) );
}

// --

static S32
backend_create ( smba_file_t *dir, CONST_STR name, S32 truncate, S32 *error_ptr )
{
	return ( smb1_create ( file_from_backend ( dir ), name, truncate, error_ptr ) );
}

// --

static S32
backend_mkdir ( smba_file_t *dir, CONST_STR name, S32 *error_ptr )
{
	return ( smb1_mkdir ( file_from_backend ( dir ), name, error_ptr ) );
}

// --

static S32
backend_remove ( smba_server_t *s, CONST_STR path, S32 *error_ptr )
{
	return ( smb1_remove ( (smb1_server_t *)s, path, error_ptr ) );
}

// --

static S32
backend_rmdir ( smba_server_t *s, CONST_STR path, S32 *error_ptr )
{
	return ( smb1_rmdir ( (smb1_server_t *)s, path, error_ptr ) );
}

// --

static S32
backend_rename ( smba_server_t *s, CONST_STR from, CONST_STR to, S32 *error_ptr )
{
	return ( smb1_rename ( (smb1_server_t *)s, from, to, error_ptr ) );
}

// --

static S32
backend_statfs ( smba_server_t *s, S32 *blocks, S32 *used, S32 *error_ptr )
{
	return ( smb1_statfs ( (smb1_server_t *)s, blocks, used, error_ptr ) );
}

// --

static S32
backend_uses_unicode ( const smba_server_t *server )
{
	return ( smb1_uses_unicode ( (const smb1_server_t *)server ) );
}

// --

static S32
backend_is_directory ( const smba_file_t *file )
{
	return ( smb1_is_directory ( file_from_backend ( file ) ) );
}

// --

static S32
backend_flush ( smba_server_t *server, S32 *error_ptr )
{
	return ( smb1_flush ( (smb1_server_t *)server, error_ptr ) );
}

// --

static S32
backend_wait_for_server ( smba_server_t *server, ULONG *signals )
{
	return ( smb1_wait_for_server ( (smb1_server_t *)server, signals ) );
}

// --

static S32
backend_error_to_errno ( const smba_server_t *server, S32 error )
{
	return ( smb1_error_to_errno ( (const smb1_server_t *)server, error ) );
}

// --

static S32
backend_get_dircache_size ( smba_server_t *server )
{
	return ( smb1_get_dircache_size ( (smb1_server_t *)server ) );
}

// --

static S32
backend_change_dircache_size ( smba_server_t *server, S32 cache_size )
{
	return ( smb1_change_dircache_size ( (smb1_server_t *)server, cache_size ) );
}

const struct smba_operations smb1_operations =
{
	.disconnect = backend_disconnect,
	.open = backend_open,
	.close = backend_close,
	.read = backend_read,
	.write = backend_write,
	.lockrec = backend_lockrec,
	.getattr = backend_getattr,
	.setattr = backend_setattr,
	.readdir = backend_readdir,
	.create = backend_create,
	.mkdir = backend_mkdir,
	.remove = backend_remove,
	.rmdir = backend_rmdir,
	.rename = backend_rename,
	.statfs = backend_statfs,
	.uses_unicode = backend_uses_unicode,
	.is_directory = backend_is_directory,
	.flush = backend_flush,
	.wait_for_server = backend_wait_for_server,
	.error_to_errno = backend_error_to_errno,
	.get_dircache_size = backend_get_dircache_size,
	.change_dircache_size = backend_change_dircache_size,
};
