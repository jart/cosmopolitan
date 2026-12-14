/*-*- mode:c;indent-tabs-mode:t;c-basic-offset:8;tab-width:8;coding:utf-8   -*-│
│ vi: set noet ft=c ts=8 sw=8 fenc=utf-8                                   :vi │
╚──────────────────────────────────────────────────────────────────────────────╝
│                                                                              │
│  Musl Libc                                                                   │
│  Copyright © 2005-2014 Rich Felker, et al.                                   │
│                                                                              │
│  Permission is hereby granted, free of charge, to any person obtaining       │
│  a copy of this software and associated documentation files (the             │
│  "Software"), to deal in the Software without restriction, including         │
│  without limitation the rights to use, copy, modify, merge, publish,         │
│  distribute, sublicense, and/or sell copies of the Software, and to          │
│  permit persons to whom the Software is furnished to do so, subject to       │
│  the following conditions:                                                   │
│                                                                              │
│  The above copyright notice and this permission notice shall be              │
│  included in all copies or substantial portions of the Software.             │
│                                                                              │
│  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,             │
│  EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF          │
│  MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.      │
│  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY        │
│  CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,        │
│  TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE           │
│  SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                      │
│                                                                              │
╚─────────────────────────────────────────────────────────────────────────────*/
#include "libc/calls/calls.h"
#include "libc/calls/struct/timespec.h"
#include "libc/calls/sysdir.internal.h"
#include "libc/calls/weirdtypes.h"
#include "libc/ctype.h"
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/mem/alg.h"
#include "libc/runtime/stack.h"
#include "libc/sock/ifaddrs.h"
#include "libc/sock/in.h"
#include "libc/sock/sock.h"
#include "libc/sock/struct/ip_mreq.h"
#include "libc/sock/struct/pollfd.h"
#include "libc/sock/struct/sockaddr.h"
#include "libc/stdio/internal.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/af.h"
#include "libc/sysv/consts/clock.h"
#include "libc/sysv/consts/iff.h"
#include "libc/sysv/consts/ip.h"
#include "libc/sysv/consts/ipproto.h"
#include "libc/sysv/consts/msg.h"
#include "libc/sysv/consts/poll.h"
#include "libc/sysv/consts/so.h"
#include "libc/sysv/consts/sock.h"
#include "libc/sysv/consts/sol.h"
#include "libc/thread/thread.h"
#include "third_party/musl/lookup.internal.h"
#include "third_party/musl/netdb.h"
#include "third_party/musl/resolv.internal.h"
__static_yoink("musl_libc_notice");

static int is_valid_hostname(const char *host)
{
	const unsigned char *s;
	if (strnlen(host, 255)-1 >= 254 || mbstowcs(0, host, 0) == -1) return 0;
	for (s=(void *)host; *s>=0x80 || *s=='.' || *s=='-' || isalnum(*s); s++);
	return !*s;
}

static int name_from_null(struct address buf[static 2], const char *name, int family, int flags)
{
	int cnt = 0;
	if (name) return 0;
	if (flags & AI_PASSIVE) {
		if (family != AF_INET6)
			buf[cnt++] = (struct address){ .family = AF_INET };
		if (family != AF_INET)
			buf[cnt++] = (struct address){ .family = AF_INET6 };
	} else {
		if (family != AF_INET6)
			buf[cnt++] = (struct address){ .family = AF_INET, .addr = { 127,0,0,1 } };
		if (family != AF_INET)
			buf[cnt++] = (struct address){ .family = AF_INET6, .addr = { [15] = 1 } };
	}
	return cnt;
}

static int name_from_builtin(struct address buf[static 2], const char *name, int family, int flags)
{
	int cnt = 0;
	if (!name) return 0;
	//
	// UNIX OSes always configure HOSTS.TXT to define "localhost".
	// However the HOSTS.TXT file on Windows doesn't do this.
	//
	//     "localhost name resolution is handled within DNS itself."
	//           —Quoth /c/Windows/System32/drivers/etc/hosts
	//
	// Therefore we most implement this as part of DNS itself.
	//
	if (!IsWindows()) return 0;
	if (!strcasecmp(name, "localhost")) {
		if (family != AF_INET6)
			buf[cnt++] = (struct address){ .family = AF_INET, .addr = { 127,0,0,1 } };
		if (family != AF_INET)
			buf[cnt++] = (struct address){ .family = AF_INET6, .addr = { [15] = 1 } };
	}
	return cnt;
}

static int name_from_numeric(struct address buf[static 1], const char *name, int family)
{
	return __lookup_ipliteral(buf, name, family);
}

static int name_from_hosts(struct address buf[static MAXADDRS], char canon[static 256], const char *name, int family)
{
	char line[512];
	size_t l = strlen(name);
	int cnt = 0, badfam = 0, have_canon = 0;

	/* get path of /etc/hosts */
	char etc_hosts_buf[256];
	const char *etc_hosts_path =
		GetHostsTxtPath(etc_hosts_buf,
				sizeof(etc_hosts_buf));

	/* open hosts definitions file */
	FILE *f = fopen(etc_hosts_path, "rbe");
	if (!f) switch (errno) {
	case ENOENT:
	case ENOTDIR:
	case EACCES:
		return 0;
	default:
		return EAI_SYSTEM;
	}

	/* read hosts definitions file */
	while (fgets(line, sizeof line, f) && cnt < MAXADDRS) {
		char *p, *z;

		if ((p=strchr(line, '#'))) *p++='\n', *p=0;
		for(p=line+1; (p=strstr(p, name)) &&
			(!isspace(p[-1]) || !isspace(p[l])); p++);
		if (!p) continue;

		/* Isolate IP address to parse */
		for (p=line; *p && !isspace(*p); p++);
		*p++ = 0;
		switch (name_from_numeric(buf+cnt, line, family)) {
		case 1:
			cnt++;
			break;
		case 0:
			continue;
		default:
			badfam = EAI_NODATA;
			break;
		}

		if (have_canon) continue;

		/* Extract first name as canonical name */
		for (; *p && isspace(*p); p++);
		for (z=p; *z && !isspace(*z); z++);
		*z = 0;
		if (is_valid_hostname(p)) {
			have_canon = 1;
			memcpy(canon, p, z-p+1);
		}
	}

	/* close hosts definitions file */
	fclose(f);
	return cnt ? cnt : badfam;
}

struct dpc_ctx {
	struct address *addrs;
	char *canon;
	int cnt;
	int rrtype;
};

#define RR_A 1
#define RR_CNAME 5
#define RR_AAAA 28

#define ABUF_SIZE 4800

static int dns_parse_callback(void *c, int rr, const void *data, int len, const void *packet, int plen)
{
	char tmp[256];
	int family;
	struct dpc_ctx *ctx = c;
	if (rr == RR_CNAME) {
		if (__dn_expand(packet, (const unsigned char *)packet + plen,
		    data, tmp, sizeof tmp) > 0 && is_valid_hostname(tmp))
			strcpy(ctx->canon, tmp);
		return 0;
	}
	if (ctx->cnt >= MAXADDRS) return 0;
	if (rr != ctx->rrtype) return 0;
	switch (rr) {
	case RR_A:
		if (len != 4) return -1;
		family = AF_INET;
		break;
	case RR_AAAA:
		if (len != 16) return -1;
		family = AF_INET6;
		break;
	default:
		__builtin_unreachable();
	}
	ctx->addrs[ctx->cnt].family = family;
	ctx->addrs[ctx->cnt].scopeid = 0;
	memcpy(ctx->addrs[ctx->cnt++].addr, data, len);
	return 0;
}

static int name_from_dns(struct address buf[static MAXADDRS], char canon[static 256], const char *name, int family, const struct resolvconf *conf)
{
#pragma GCC push_options
#pragma GCC diagnostic ignored "-Wframe-larger-than="
	unsigned char abuf[2][ABUF_SIZE];
	CheckLargeStackAllocation(abuf, sizeof(abuf));
#pragma GCC pop_options
	unsigned char qbuf[2][280];
	const unsigned char *qp[2] = { qbuf[0], qbuf[1] };
	unsigned char *ap[2] = { abuf[0], abuf[1] };
	int qlens[2], alens[2], qtypes[2];
	int i, nq = 0;
	struct dpc_ctx ctx = { .addrs = buf, .canon = canon };
	const struct { int af; int rr; } afrr[2] = {
		{ .af = AF_INET6, .rr = RR_A },
		{ .af = AF_INET, .rr = RR_AAAA },
	};

	for (i=0; i<2; i++) {
		if (family != afrr[i].af) {
			qlens[nq] = __res_mkquery(0, name, 1, afrr[i].rr,
				0, 0, 0, qbuf[nq], sizeof *qbuf);
			if (qlens[nq] == -1)
				return 0;
			qtypes[nq] = afrr[i].rr;
			qbuf[nq][3] = 0; /* don't need AD flag */
			/* Ensure query IDs are distinct. */
			if (nq && qbuf[nq][0] == qbuf[0][0])
				qbuf[nq][0]++;
			nq++;
		}
	}

	if (__res_msend_rc(nq, qp, qlens, ap, alens, sizeof *abuf, conf) < 0)
		return EAI_SYSTEM;

	for (i=0; i<nq; i++) {
		if (alens[i] < 4 || (abuf[i][3] & 15) == 2) return EAI_AGAIN;
		if ((abuf[i][3] & 15) == 3) return 0;
		if ((abuf[i][3] & 15) != 0) return EAI_FAIL;
	}

	for (i=nq-1; i>=0; i--) {
		ctx.rrtype = qtypes[i];
		if (alens[i] > sizeof(abuf[i])) alens[i] = sizeof abuf[i];
		__dns_parse(abuf[i], alens[i], dns_parse_callback, &ctx);
	}

	if (ctx.cnt) return ctx.cnt;
	return EAI_NODATA;
}

static int name_from_dns_search(struct address buf[static MAXADDRS], char canon[static 256], const char *name, int family)
{
	char search[256];
	struct resolvconf conf;
	size_t l, dots;
	char *p, *z;

	if (__get_resolv_conf(&conf, search, sizeof search) < 0) return -1;

	/* Count dots, suppress search when >=ndots or name ends in
	 * a dot, which is an explicit request for global scope. */
	for (dots=l=0; name[l]; l++) if (name[l]=='.') dots++;
	if (dots >= conf.ndots || name[l-1]=='.') *search = 0;

	/* Strip final dot for canon, fail if multiple trailing dots. */
	if (name[l-1]=='.') l--;
	if (!l || name[l-1]=='.') return EAI_NONAME;

	/* This can never happen; the caller already checked length. */
	if (l >= 256) return EAI_NONAME;

	/* Name with search domain appended is setup in canon[]. This both
	 * provides the desired default canonical name (if the requested
	 * name is not a CNAME record) and serves as a buffer for passing
	 * the full requested name to name_from_dns. */
	memcpy(canon, name, l);
	canon[l] = '.';

	for (p=search; *p; p=z) {
		for (; isspace(*p); p++);
		for (z=p; *z && !isspace(*z); z++);
		if (z==p) break;
		if (z-p < 256 - l - 1) {
			memcpy(canon+l+1, p, z-p);
			canon[z-p+1+l] = 0;
			int cnt = name_from_dns(buf, canon, canon, family, &conf);
			if (cnt) return cnt;
		}
	}

	canon[l] = 0;
	return name_from_dns(buf, canon, name, family, &conf);
}

/*
 * Multicast DNS (RFC 6762) resolver for names in the .local domain.
 *
 * [jart] Musl has no mDNS support, so names like "foo.local" would
 * otherwise go to the unicast DNS server, which can't answer them.
 *
 * We try to bind UDP port 5353 (shared via SO_REUSEADDR/SO_REUSEPORT
 * with mDNSResponder/Avahi/systemd-resolved) and join the 224.0.0.251
 * group, since some responders (e.g. systemd-resolved) ignore queries
 * that don't originate from port 5353 and only answer via multicast.
 * If that's not possible (e.g. Windows) we fall back to the one-shot
 * "legacy unicast" style query from an ephemeral port (RFC 6762 §6.7)
 * which responders like mDNSResponder and Avahi answer directly.
 */

#define MDNS_PORT 5353
#define MDNS_GROUP 0xe00000fb /* 224.0.0.251 */
#define MDNS_TIMEOUT_MS 1000
#define MDNS_LINGER_MS 50
#define MDNS_MAXIFS 16

static int is_mdns_name(const char *name)
{
	size_t l = strlen(name);
	if (l && name[l-1] == '.') l--;
	return l > 6 && !strncasecmp(name + l - 6, ".local", 6);
}

static unsigned long mdns_mtime(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0 && errno == ENOSYS)
		clock_gettime(CLOCK_REALTIME, &ts);
	return (unsigned long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int mdns_mkquery(unsigned char *q, int qsize, const char *name, int family, int shared)
{
	int ql = -1, qd = 0, i;
	const struct { int af; int rr; } afrr[2] = {
		{ .af = AF_INET6, .rr = RR_A },
		{ .af = AF_INET, .rr = RR_AAAA },
	};
	for (i=0; i<2; i++) {
		if (family == afrr[i].af) continue;
		if (!qd) {
			ql = __res_mkquery(0, name, 1, afrr[i].rr,
				0, 0, 0, q, qsize);
			if (ql == -1) return -1;
		} else {
			/* Append second question, pointing to first name */
			if (ql + 6 > qsize) return -1;
			q[ql++] = 0xc0;
			q[ql++] = 12;
			q[ql++] = afrr[i].rr >> 8;
			q[ql++] = afrr[i].rr;
			q[ql++] = 0;
			q[ql++] = 1;
		}
		qd++;
	}
	/* mDNS queries have no flags; multicast queries use ID zero */
	q[2] = q[3] = 0;
	q[4] = 0;
	q[5] = qd;
	if (shared) q[0] = q[1] = 0;
	return ql;
}

static int mdns_name_eq(const char *rname, const char *name)
{
	size_t l = strlen(name);
	if (l && name[l-1] == '.') l--;
	return !strncasecmp(rname, name, l) && !rname[l];
}

static int mdns_parse(const unsigned char *r, int rlen, const char *name, int family, struct address buf[static MAXADDRS], int cnt)
{
	const unsigned char *p = r + 12, *e = r + rlen;
	int qd, rrs, n, type, class, len, af, i;
	char tmp[256];

	if (rlen < 12) return cnt;
	if (!(r[2] & 0x80) || (r[2] & 0x78)) return cnt; /* QR, OPCODE=0 */
	qd = r[4]*256 + r[5];
	rrs = r[6]*256 + r[7] + r[8]*256 + r[9] + r[10]*256 + r[11];
	while (qd--) {
		if ((n = __dn_expand(r, e, p, tmp, sizeof tmp)) < 0) return cnt;
		p += n + 4;
		if (p > e) return cnt;
	}
	/* Check answer, authority, and additional sections, since
	 * responders often put the other address family in the latter */
	while (rrs-- && cnt < MAXADDRS) {
		if ((n = __dn_expand(r, e, p, tmp, sizeof tmp)) < 0) return cnt;
		p += n;
		if (e - p < 10) return cnt;
		type = p[0]*256 + p[1];
		class = (p[2]*256 + p[3]) & 0x7fff; /* drop cache-flush bit */
		len = p[8]*256 + p[9];
		p += 10;
		if (len > e - p) return cnt;
		if (class == 1 && mdns_name_eq(tmp, name)) {
			af = 0;
			if (type == RR_A && len == 4 && family != AF_INET6)
				af = AF_INET;
			/* link-local addresses are useless without a scope id */
			if (type == RR_AAAA && len == 16 && family != AF_INET &&
			    !(p[0] == 0xfe && (p[1] & 0xc0) == 0x80))
				af = AF_INET6;
			if (af) {
				for (i=0; i<cnt; i++)
					if (buf[i].family == af &&
					    !memcmp(buf[i].addr, p, len))
						break;
				if (i == cnt) {
					memset(buf+cnt, 0, sizeof *buf);
					buf[cnt].family = af;
					memcpy(buf[cnt].addr, p, len);
					cnt++;
				}
			}
		}
		p += len;
	}
	return cnt;
}

static void mdns_cleanup(void *p)
{
	close(*(int *)p);
}

/* [jart] Multicast only goes out the interface the routing table
 * picks for 224.0.0.251 (e.g. en0) so hosts on other links, such as
 * virtual machines behind a bridge, never see the query. Like the
 * system's mDNS daemon, we use every multicast capable interface. */
static int mdns_ifaces(struct in_addr ifs[static MDNS_MAXIFS])
{
	struct ifaddrs *ifa, *p;
	int n = 0;
	if (getifaddrs(&ifa)) return 0;
	for (p = ifa; p && n < MDNS_MAXIFS; p = p->ifa_next) {
		if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
		if (!(p->ifa_flags & IFF_UP)) continue;
		if (p->ifa_flags & IFF_LOOPBACK) continue;
		if (IFF_MULTICAST && !(p->ifa_flags & IFF_MULTICAST)) continue;
		ifs[n++] = ((struct sockaddr_in *)p->ifa_addr)->sin_addr;
	}
	freeifaddrs(ifa);
	return n;
}

/* Sends query out each interface, or the default one if we have no
 * list or if every per interface send failed. Returns -1 on EPERM. */
static int mdns_send(int fd, const unsigned char *q, int ql,
                     const struct sockaddr_in *to,
                     const struct in_addr *ifs, int nifs)
{
	int i, sent = 0;
	for (i=0; i<nifs; i++) {
		if (setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF,
		               &ifs[i], sizeof ifs[i]))
			continue;
		if (sendto(fd, q, ql, MSG_NOSIGNAL,
		           (void *)to, sizeof *to) >= 0)
			sent = 1;
		else if (errno == EPERM)
			return -1; /* [jart] pledge() lacking inet */
	}
	if (!sent && sendto(fd, q, ql, MSG_NOSIGNAL,
	                    (void *)to, sizeof *to) < 0 && errno == EPERM)
		return -1;
	return 0;
}

static int name_from_mdns(struct address buf[static MAXADDRS], const char *name, int family)
{
#pragma GCC push_options
#pragma GCC diagnostic ignored "-Wframe-larger-than="
	unsigned char abuf[ABUF_SIZE];
	CheckLargeStackAllocation(abuf, sizeof(abuf));
#pragma GCC pop_options
	unsigned char qbuf[280];
	struct in_addr ifs[MDNS_MAXIFS];
	int fd, ql, rlen, cs, shared = 0, sends = 0, cnt = 0, n, wait, i, nifs;
	unsigned long now, deadline, next_send;
	struct sockaddr_in from, to = {
		.sin_family = AF_INET,
		.sin_port = htons(MDNS_PORT),
		.sin_addr.s_addr = htonl(MDNS_GROUP),
	};
	socklen_t fromlen;

	if (!is_mdns_name(name)) return 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	nifs = mdns_ifaces(ifs);
	fd = socket(AF_INET, SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK, 0);
	if (fd < 0) {
		pthread_setcancelstate(cs, 0);
		return 0;
	}

	/* Try to share port 5353 with the system's mDNS daemon. On
	 * Windows SO_REUSEADDR means SO_EXCLUSIVEADDRUSE, so don't. */
	if (!IsWindows()) {
		struct sockaddr_in sin = {
			.sin_family = AF_INET,
			.sin_port = htons(MDNS_PORT),
		};
		struct ip_mreq mr = {
			.imr_multiaddr.s_addr = htonl(MDNS_GROUP),
		};
		unsigned char ttl = 255;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &(int){1}, sizeof(int));
		setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &(int){1}, sizeof(int));
		if (!bind(fd, (void *)&sin, sizeof sin)) {
			/* join the group on every interface we'll query */
			for (i=0; i<nifs; i++) {
				mr.imr_interface = ifs[i];
				if (!setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP,
				                &mr, sizeof mr))
					shared = 1;
			}
			if (!shared) {
				mr.imr_interface.s_addr = 0;
				shared = !setsockopt(fd, IPPROTO_IP,
				    IP_ADD_MEMBERSHIP, &mr, sizeof mr);
			}
		}
		if (shared) {
			setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
		} else {
			close(fd);
			fd = socket(AF_INET, SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK, 0);
			if (fd < 0) {
				pthread_setcancelstate(cs, 0);
				return 0;
			}
		}
	}

	ql = mdns_mkquery(qbuf, sizeof qbuf, name, family, shared);
	if (ql < 0) {
		close(fd);
		pthread_setcancelstate(cs, 0);
		return 0;
	}

	pthread_cleanup_push(mdns_cleanup, &fd);
	pthread_setcancelstate(cs, 0);

	now = next_send = mdns_mtime();
	deadline = now + MDNS_TIMEOUT_MS;
	while ((now = mdns_mtime()) < deadline) {
		/* Send query at 0ms, 250ms, and 500ms until answered */
		if (!cnt && sends < 3 && now >= next_send) {
			if (mdns_send(fd, qbuf, ql, &to, ifs, nifs) < 0)
				break; /* [jart] pledge() lacking inet */
			sends++;
			next_send = now + 250;
		}
		wait = deadline - now;
		if (!cnt && sends < 3 && next_send - now < wait)
			wait = next_send - now;
		if (poll(&(struct pollfd){ fd, POLLIN }, 1, wait) <= 0)
			continue;
		for (;;) {
			fromlen = sizeof from;
			rlen = recvfrom(fd, abuf, sizeof abuf, 0,
				(void *)&from, &fromlen);
			if (rlen < 0) break;
			if (from.sin_port != htons(MDNS_PORT)) continue;
			/* Legacy unicast replies echo our query ID */
			if (!shared && (rlen < 2 ||
			    abuf[0] != qbuf[0] || abuf[1] != qbuf[1]))
				continue;
			n = mdns_parse(abuf, rlen, name, family, buf, cnt);
			if (n > cnt) {
				/* Got an answer; briefly linger in case
				 * the other address family arrives later */
				if (!cnt) deadline = mdns_mtime() + MDNS_LINGER_MS;
				cnt = n;
			}
		}
		if (errno == EPERM) break;
	}

	pthread_cleanup_pop(1);
	return cnt;
}

static const struct policy {
	unsigned char addr[16];
	unsigned char len, mask;
	unsigned char prec, label;
} defpolicy[] = {
	{ "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\1", 15, 0xff, 50, 0 },
	{ "\0\0\0\0\0\0\0\0\0\0\xff\xff", 11, 0xff, 35, 4 },
	{ "\x20\2", 1, 0xff, 30, 2 },
	{ "\x20\1", 3, 0xff, 5, 5 },
	{ "\xfc", 0, 0xfe, 3, 13 },
#if 0
	/* These are deprecated and/or returned to the address
	 * pool, so despite the RFC, treating them as special
	 * is probably wrong. */
	{ "", 11, 0xff, 1, 3 },
	{ "\xfe\xc0", 1, 0xc0, 1, 11 },
	{ "\x3f\xfe", 1, 0xff, 1, 12 },
#endif
	/* Last rule must match all addresses to stop loop. */
	{ "", 0, 0, 40, 1 },
};

static const struct policy *policyof(const struct in6_addr *a)
{
	int i;
	for (i=0; ; i++) {
		if (memcmp(a->s6_addr, defpolicy[i].addr, defpolicy[i].len))
			continue;
		if ((a->s6_addr[defpolicy[i].len] & defpolicy[i].mask)
		    != defpolicy[i].addr[defpolicy[i].len])
			continue;
		return defpolicy+i;
	}
}

static int labelof(const struct in6_addr *a)
{
	return policyof(a)->label;
}

static int scopeof(const struct in6_addr *a)
{
	if (IN6_IS_ADDR_MULTICAST(a)) return a->s6_addr[1] & 15;
	if (IN6_IS_ADDR_LINKLOCAL(a)) return 2;
	if (IN6_IS_ADDR_LOOPBACK(a)) return 2;
	if (IN6_IS_ADDR_SITELOCAL(a)) return 5;
	return 14;
}

static int prefixmatch(const struct in6_addr *s, const struct in6_addr *d)
{
	/* FIXME: The common prefix length should be limited to no greater
	 * than the nominal length of the prefix portion of the source
	 * address. However the definition of the source prefix length is
	 * not clear and thus this limiting is not yet implemented. */
	unsigned i;
	for (i=0; i<128 && !((s->s6_addr[i/8]^d->s6_addr[i/8])&(128>>(i%8))); i++);
	return i;
}

#define DAS_USABLE              0x40000000
#define DAS_MATCHINGSCOPE       0x20000000
#define DAS_MATCHINGLABEL       0x10000000
#define DAS_PREC_SHIFT          20
#define DAS_SCOPE_SHIFT         16
#define DAS_PREFIX_SHIFT        8
#define DAS_ORDER_SHIFT         0

static int addrcmp(const void *_a, const void *_b)
{
	const struct address *a = _a, *b = _b;
	return b->sortkey - a->sortkey;
}

int __lookup_name(struct address buf[static MAXADDRS], char canon[static 256], const char *name, int family, int flags)
{
	int cnt = 0, i, j;

	*canon = 0;
	if (name) {
		/* reject empty name and check len so it fits into temp bufs */
		size_t l = strnlen(name, 255);
		if (l-1 >= 254)
			return EAI_NONAME;
		memcpy(canon, name, l+1);
	}

	/* Procedurally, a request for v6 addresses with the v4-mapped
	 * flag set is like a request for unspecified family, followed
	 * by filtering of the results. */
	if (flags & AI_V4MAPPED) {
		if (family == AF_INET6) family = AF_UNSPEC;
		else flags -= AI_V4MAPPED;
	}

	/* Try each backend until there's at least one result. */
	cnt = name_from_null(buf, name, family, flags);
	if (!cnt) cnt = name_from_builtin(buf, name, family, flags);
	if (!cnt) cnt = name_from_numeric(buf, name, family);
	if (!cnt && !(flags & AI_NUMERICHOST)) {
		cnt = name_from_hosts(buf, canon, name, family);
		if (!cnt) cnt = name_from_mdns(buf, name, family);
		if (!cnt) cnt = name_from_dns_search(buf, canon, name, family);
	}
	if (cnt<=0) return cnt ? cnt : EAI_NONAME;

	/* Filter/transform results for v4-mapped lookup, if requested. */
	if (flags & AI_V4MAPPED) {
		if (!(flags & AI_ALL)) {
			/* If any v6 results exist, remove v4 results. */
			for (i=0; i<cnt && buf[i].family != AF_INET6; i++);
			if (i<cnt) {
				for (j=0; i<cnt; i++) {
					if (buf[i].family == AF_INET6)
						buf[j++] = buf[i];
				}
				cnt = i = j;
			}
		}
		/* Translate any remaining v4 results to v6 */
		for (i=0; i<cnt; i++) {
			if (buf[i].family != AF_INET) continue;
			memcpy(buf[i].addr+12, buf[i].addr, 4);
			memcpy(buf[i].addr, "\0\0\0\0\0\0\0\0\0\0\xff\xff", 12);
			buf[i].family = AF_INET6;
		}
	}

	/* No further processing is needed if there are fewer than 2
	 * results or if there are only IPv4 results. */
	if (cnt<2 || family==AF_INET) return cnt;
	for (i=0; i<cnt; i++) if (buf[i].family != AF_INET) break;
	if (i==cnt) return cnt;

	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	/* The following implements a subset of RFC 3484/6724 destination
	 * address selection by generating a single 31-bit sort key for
	 * each address. Rules 3, 4, and 7 are omitted for having
	 * excessive runtime and code size cost and dubious benefit.
	 * So far the label/precedence table cannot be customized. */
	for (i=0; i<cnt; i++) {
		int family = buf[i].family;
		int key = 0;
		struct sockaddr_in6 sa6 = { 0 }, da6 = {
			.sin6_family = AF_INET6,
			.sin6_scope_id = buf[i].scopeid,
			.sin6_port = 65535
		};
		struct sockaddr_in sa4 = { 0 }, da4 = {
			.sin_family = AF_INET,
			.sin_port = 65535
		};
		void *sa, *da;
		socklen_t salen, dalen;
		if (family == AF_INET6) {
			memcpy(da6.sin6_addr.s6_addr, buf[i].addr, 16);
			da = &da6; dalen = sizeof da6;
			sa = &sa6; salen = sizeof sa6;
		} else {
			memcpy(sa6.sin6_addr.s6_addr,
				"\0\0\0\0\0\0\0\0\0\0\xff\xff", 12);
			memcpy(da6.sin6_addr.s6_addr+12, buf[i].addr, 4);
			memcpy(da6.sin6_addr.s6_addr,
				"\0\0\0\0\0\0\0\0\0\0\xff\xff", 12);
			memcpy(da6.sin6_addr.s6_addr+12, buf[i].addr, 4);
			memcpy(&da4.sin_addr, buf[i].addr, 4);
			da = &da4; dalen = sizeof da4;
			sa = &sa4; salen = sizeof sa4;
		}
		const struct policy *dpolicy = policyof(&da6.sin6_addr);
		int dscope = scopeof(&da6.sin6_addr);
		int dlabel = dpolicy->label;
		int dprec = dpolicy->prec;
		int prefixlen = 0;
		int fd = socket(family, SOCK_DGRAM|SOCK_CLOEXEC, IPPROTO_UDP);
		if (fd >= 0) {
			if (!connect(fd, da, dalen)) {
				key |= DAS_USABLE;
				if (!getsockname(fd, sa, &salen)) {
					if (family == AF_INET) memcpy(
						sa6.sin6_addr.s6_addr+12,
						&sa4.sin_addr, 4);
					if (dscope == scopeof(&sa6.sin6_addr))
						key |= DAS_MATCHINGSCOPE;
					if (dlabel == labelof(&sa6.sin6_addr))
						key |= DAS_MATCHINGLABEL;
					prefixlen = prefixmatch(&sa6.sin6_addr,
						&da6.sin6_addr);
				}
			}
			close(fd);
		}
		key |= dprec << DAS_PREC_SHIFT;
		key |= (15-dscope) << DAS_SCOPE_SHIFT;
		key |= prefixlen << DAS_PREFIX_SHIFT;
		key |= (MAXADDRS-i) << DAS_ORDER_SHIFT;
		buf[i].sortkey = key;
	}
	qsort(buf, cnt, sizeof *buf, addrcmp);

	pthread_setcancelstate(cs, 0);

	return cnt;
}
