/* libmnp - a client of the Mednafen netplay protocol 3. LGPL-2.1-or-later, see LICENSE.
   Written from the protocol as Mednafen 1.32 and mednafen-server 0.5.2 use it (see mnp.h). */
#include "mnp/mnp.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <zlib.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define BAD_SOCK INVALID_SOCKET
#define sock_close closesocket
#define WOULD_BLOCK() (WSAGetLastError() == WSAEWOULDBLOCK)
#define IN_PROGRESS() (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINPROGRESS)
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
typedef int sock_t;
#define BAD_SOCK (-1)
#define sock_close close
#define WOULD_BLOCK() (errno == EAGAIN || errno == EWOULDBLOCK)
#define IN_PROGRESS() (errno == EINPROGRESS)
#endif

/* commands of protocol 3 (mednafen-server 0.5.2, Mednafen src/netplay.h) */
enum
{
	CMD_SETFPS = 0x40, CMD_NOP = 0x41, CMD_CTRL_CHANGE = 0x43, CMD_CTRL_CHANGE_ACK = 0x44,
	CMD_CTRLR_SWAP_NOTIF = 0x68, CMD_CTRLR_TAKE = 0x70, CMD_CTRLR_DROP = 0x71, CMD_CTRLR_DUPE = 0x72,
	CMD_CTRLR_SWAP = 0x78, CMD_LOADSTATE = 0x80, CMD_REQUEST_STATE = 0x81, CMD_TEXT = 0x90,
	CMD_SERVERTEXT = 0x93, CMD_ECHO = 0x94, CMD_INTEGRITY = 0x95, CMD_INTEGRITY_RES = 0x96,
	CMD_SETNICK = 0x98, CMD_PLAYERJOINED = 0xA0, CMD_PLAYERLEFT = 0xA1, CMD_YOUJOINED = 0xB0,
	CMD_YOULEFT = 0xB1, CMD_NICKCHANGED = 0xB8, CMD_SET_MEDIA = 0xD0, CMD_CTRLR_TAKE_NOTIF = 0xF0,
	CMD_CTRLR_DROP_NOTIF = 0xF1, CMD_CTRLR_DUPE_NOTIF = 0xF2, CMD_QUIT = 0xFF
};

#define LOGIN_SIZE 97			/* login_data_t of protocol 3 */
#define MAX_PAYLOAD (12u << 20)	/* a state of up to 12 MB (Mednafen's own limit) */
#define MAX_PLAYERS 64

struct mnp
{
	sock_t s;
	int connected;			/* the TCP connection is up, the login sent */
	int joined;			/* YOUJOINED */
	int closed;
	char err[256];
	mnp_callbacks cb;
	/* login */
	uint8_t login[4 + LOGIN_SIZE + 2 * 256];
	size_t login_len;
	uint32_t fps;
	uint8_t sizes[MNP_MAX_CONTROLLERS];
	int controllers;
	size_t frame_size;		/* the input of all controllers */
	size_t total;			/* the frame in the stream: max(frame_size, 4) + the command byte */
	uint32_t local_mask;
	size_t local_size;
	/* buffers */
	uint8_t *in;
	size_t in_len, in_cap;
	uint8_t *out;
	size_t out_len, out_cap;
	mnp_player players[MAX_PLAYERS];
	int nplayers;
	char nick[MNP_NICK_MAX];
};

static int net_init(void)
{
#ifdef _WIN32
	static int done;
	if (!done)
	{
		WSADATA w;
		if (WSAStartup(MAKEWORD(2, 2), &w) != 0)
			return -1;
		done = 1;
	}
#endif
	return 0;
}

static unsigned now_ms(void)
{
#ifdef _WIN32
	return GetTickCount();
#else
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned) (ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
#endif
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t) v;
	p[1] = (uint8_t) (v >> 8);
	p[2] = (uint8_t) (v >> 16);
	p[3] = (uint8_t) (v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t) p[3] << 24);
}

static void fail(mnp *m, const char *fmt, ...)
{
	if (m->closed)
		return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(m->err, sizeof(m->err), fmt, ap);
	va_end(ap);
	m->closed = 1;
	m->joined = 0;
	if (m->s != BAD_SOCK)
		sock_close(m->s);
	m->s = BAD_SOCK;
}

static int grow(uint8_t **buf, size_t *cap, size_t need)
{
	if (need <= *cap)
		return 0;
	size_t c = *cap ? *cap : 4096;
	while (c < need)
		c *= 2;
	uint8_t *n = (uint8_t *) realloc(*buf, c);
	if (!n)
		return -1;
	*buf = n;
	*cap = c;
	return 0;
}

static int queue(mnp *m, const void *data, size_t len)
{
	if (m->closed)
		return -1;
	if (grow(&m->out, &m->out_cap, m->out_len + len))
	{
		fail(m, "Out of memory");
		return -1;
	}
	memcpy(m->out + m->out_len, data, len);
	m->out_len += len;
	return 0;
}

/* a command: [cmd] [our input size of zeros] [32-bit length or value] [payload] */
static int send_cmd(mnp *m, int cmd, uint32_t len, const void *payload)
{
	if (m->closed || !m->connected)
		return -1;
	uint8_t head[1 + 4];
	size_t n = 1 + m->local_size + 4;
	if (grow(&m->out, &m->out_cap, m->out_len + n + (payload ? len : 0)))
	{
		fail(m, "Out of memory");
		return -1;
	}
	head[0] = (uint8_t) cmd;
	memcpy(m->out + m->out_len, head, 1);
	memset(m->out + m->out_len + 1, 0, m->local_size);
	put32(m->out + m->out_len + 1 + m->local_size, len);
	m->out_len += n;
	if (payload && len)
		return queue(m, payload, len);
	return 0;
}

static void set_local(mnp *m, uint32_t mask)
{
	m->local_mask = mask;
	m->local_size = 0;
	for (int i = 0; i < m->controllers; i++)
		if (mask & (1u << i))
			m->local_size += m->sizes[i];
}

mnp *mnp_connect(const char *host, int port, const mnp_login *login, const mnp_callbacks *cb,
	char *err, size_t err_size)
{
	if (err && err_size)
		err[0] = 0;
	if (!login || login->controllers < 1 || login->controllers > MNP_MAX_CONTROLLERS)
	{
		if (err)
			snprintf(err, err_size, "Bad number of controllers");
		return NULL;
	}
	if (net_init())
	{
		if (err)
			snprintf(err, err_size, "Could not start the network");
		return NULL;
	}
	char portstr[16];
	snprintf(portstr, sizeof(portstr), "%d", port > 0 ? port : MNP_DEFAULT_PORT);
	struct addrinfo hints, *res = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res)
	{
		if (err)
			snprintf(err, err_size, "Unknown host: %s", host);
		return NULL;
	}
	sock_t s = socket(res->ai_family, SOCK_STREAM, IPPROTO_TCP);
	if (s == BAD_SOCK)
	{
		freeaddrinfo(res);
		if (err)
			snprintf(err, err_size, "Could not create a socket");
		return NULL;
	}
	int one = 1;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *) &one, sizeof(one));	/* a frame a packet */
#ifdef _WIN32
	u_long nb = 1;
	ioctlsocket(s, FIONBIO, &nb);
#else
	fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
#endif
	int r = connect(s, res->ai_addr, (int) res->ai_addrlen);
	freeaddrinfo(res);
	if (r != 0 && !IN_PROGRESS())
	{
		sock_close(s);
		if (err)
			snprintf(err, err_size, "Could not connect to %s:%s", host, portstr);
		return NULL;
	}

	mnp *m = (mnp *) calloc(1, sizeof(mnp));
	if (!m)
	{
		sock_close(s);
		return NULL;
	}
	m->s = s;
	if (cb)
		m->cb = *cb;
	m->fps = login->fps ? login->fps : 60u << 24;
	m->controllers = login->controllers;
	memcpy(m->sizes, login->controller_size, MNP_MAX_CONTROLLERS);
	for (int i = 0; i < m->controllers; i++)
		m->frame_size += m->sizes[i];
	m->total = (m->frame_size < 4 ? 4 : m->frame_size) + 1;	/* the server's "hack" too */

	/* the login: length, login_data_t, nickname, emulator name */
	const char *nick = login->nick ? login->nick : "";
	const char *emu = login->emulator ? login->emulator : "";
	size_t nl = strlen(nick), el = strlen(emu);
	if (nl > 255)
		nl = 255;
	if (el > 64)
		el = 64;
	uint8_t *l = m->login + 4;
	memset(m->login, 0, sizeof(m->login));
	memcpy(l, login->gameid, 16);
	if (login->password && login->password[0])
	{
		mnp_md5 c;
		mnp_md5_init(&c);
		mnp_md5_update(&c, login->password, strlen(login->password));
		mnp_md5_final(&c, l + 16);
	}
	l[32] = 3;				/* protocol */
	l[33] = (uint8_t) m->controllers;
	put32(l + 36, (uint32_t) el);
	memcpy(l + 48, login->controller_size, MNP_MAX_CONTROLLERS);
	memcpy(l + 80, login->controller_type, MNP_MAX_CONTROLLERS);
	l[96] = (uint8_t) login->local_players;
	memcpy(l + LOGIN_SIZE, nick, nl);
	memcpy(l + LOGIN_SIZE + nl, emu, el);
	m->login_len = 4 + LOGIN_SIZE + nl + el;
	put32(m->login, (uint32_t) (LOGIN_SIZE + nl + el));
	return m;
}

int mnp_poll(mnp *m, int timeout_ms)
{
	if (!m || m->closed)
		return MNP_CLOSED;
	fd_set rd, wr;
	FD_ZERO(&rd);
	FD_ZERO(&wr);
	FD_SET(m->s, &rd);
	if (!m->connected || m->out_len)
		FD_SET(m->s, &wr);
	struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
	if (select((int) m->s + 1, &rd, &wr, NULL, &tv) < 0)
		return m->closed ? MNP_CLOSED : MNP_WAIT;
	if (!m->connected)
	{
		if (!FD_ISSET(m->s, &wr))
			return MNP_WAIT;
		int e = 0;
		socklen_t el = sizeof(e);
		getsockopt(m->s, SOL_SOCKET, SO_ERROR, (char *) &e, &el);
		if (e)
		{
			fail(m, "Could not connect to the server");
			return MNP_CLOSED;
		}
		m->connected = 1;
		queue(m, m->login, m->login_len);
	}
	/* send */
	while (m->out_len)
	{
		int n = send(m->s, (const char *) m->out, (int) (m->out_len > 65536 ? 65536 : m->out_len), 0);
		if (n < 0)
		{
			if (WOULD_BLOCK())
				break;
			fail(m, "The connection was lost");
			return MNP_CLOSED;
		}
		memmove(m->out, m->out + n, m->out_len - n);
		m->out_len -= n;
	}
	/* receive */
	for (;;)
	{
		if (grow(&m->in, &m->in_cap, m->in_len + 65536))
		{
			fail(m, "Out of memory");
			return MNP_CLOSED;
		}
		int n = recv(m->s, (char *) m->in + m->in_len, 65536, 0);
		if (n == 0)
		{
			fail(m, "The server closed the connection");
			return MNP_CLOSED;
		}
		if (n < 0)
		{
			if (WOULD_BLOCK())
				break;
			fail(m, "The connection was lost");
			return MNP_CLOSED;
		}
		m->in_len += n;
	}
	return MNP_WAIT;
}

/* ---- players ---- */

static mnp_player *find_player(mnp *m, const char *nick)
{
	for (int i = 0; i < m->nplayers; i++)
		if (!strcmp(m->players[i].nick, nick))
			return &m->players[i];
	return NULL;
}

static void notify_players(mnp *m)
{
	if (m->cb.players)
		m->cb.players(m->cb.user);
}

/* ---- the stream ---- */

static void do_load(mnp *m, const uint8_t *p, uint32_t len)
{
	if (len < 4)
		return;
	uLongf size = get32(p);
	if (size > MAX_PAYLOAD)
		return;
	uint8_t *raw = (uint8_t *) malloc(size ? size : 1);
	if (!raw)
		return;
	if (uncompress(raw, &size, p + 4, len - 4) == Z_OK && m->cb.load_state)
		m->cb.load_state(m->cb.user, raw, size);
	free(raw);
}

static void process(mnp *m, int cmd, uint32_t len, const uint8_t *p, uint32_t plen)
{
	char text[2048];
	switch (cmd)
	{
	case CMD_CTRL_CHANGE:
		/* acknowledged with the old input size, then the new controllers */
		send_cmd(m, CMD_CTRL_CHANGE_ACK, len, NULL);
		set_local(m, len);
		for (int i = 0; i < m->nplayers; i++)
			if (m->players[i].self)
				m->players[i].mask = len;
		notify_players(m);
		break;
	case CMD_REQUEST_STATE:
		mnp_send_state(m);
		break;
	case CMD_LOADSTATE:
		do_load(m, p, plen);
		break;
	case CMD_TEXT:
		if (plen >= 4)
		{
			uint32_t nl = get32(p);
			if (nl > plen - 4)
				break;
			char nick[MNP_NICK_MAX];
			size_t k = nl < sizeof(nick) - 1 ? nl : sizeof(nick) - 1;
			memcpy(nick, p + 4, k);
			nick[k] = 0;
			size_t tl = plen - 4 - nl < sizeof(text) - 1 ? plen - 4 - nl : sizeof(text) - 1;
			memcpy(text, p + 4 + nl, tl);
			text[tl] = 0;
			if (m->cb.text)
				m->cb.text(m->cb.user, nl ? nick : NULL, text);
		}
		break;
	case CMD_SERVERTEXT:
	{
		size_t tl = plen < sizeof(text) - 1 ? plen : sizeof(text) - 1;
		memcpy(text, p, tl);
		text[tl] = 0;
		if (m->cb.text)
			m->cb.text(m->cb.user, NULL, text);
		break;
	}
	case CMD_ECHO:
		if (plen == 4 && m->cb.ping)
			m->cb.ping(m->cb.user, now_ms() - get32(p));
		break;
	case CMD_INTEGRITY:
	{
		uint8_t md5[16];
		if (m->cb.state_md5 && m->cb.state_md5(m->cb.user, md5) == 0)
			send_cmd(m, CMD_INTEGRITY_RES, 16, md5);
		break;
	}
	case CMD_YOUJOINED: case CMD_PLAYERJOINED: case CMD_YOULEFT: case CMD_PLAYERLEFT:
		if (plen >= 8)
		{
			uint32_t mask = get32(p);
			char nick[MNP_NICK_MAX];
			size_t k = plen - 8 < sizeof(nick) - 1 ? plen - 8 : sizeof(nick) - 1;
			memcpy(nick, p + 8, k);
			nick[k] = 0;
			if (cmd == CMD_YOUJOINED || cmd == CMD_PLAYERJOINED)
			{
				mnp_player *pl = find_player(m, nick);
				if (!pl && m->nplayers < MAX_PLAYERS)
					pl = &m->players[m->nplayers++];
				if (pl)
				{
					strcpy(pl->nick, nick);
					pl->mask = mask;
					pl->self = cmd == CMD_YOUJOINED;
				}
				if (cmd == CMD_YOUJOINED)
				{
					strcpy(m->nick, nick);
					set_local(m, mask);
					m->joined = 1;
					send_cmd(m, CMD_SETFPS, m->fps, NULL);
				}
			}
			else
			{
				mnp_player *pl = find_player(m, nick);
				if (pl)
				{
					*pl = m->players[--m->nplayers];
				}
				if (cmd == CMD_YOULEFT)
				{
					set_local(m, 0);
					m->joined = 0;
				}
			}
			notify_players(m);
		}
		break;
	case CMD_NICKCHANGED:
	{
		size_t tl = plen < sizeof(text) - 1 ? plen : sizeof(text) - 1;
		memcpy(text, p, tl);
		text[tl] = 0;
		char *nn = strchr(text, '\n');
		if (nn)
		{
			*nn++ = 0;
			mnp_player *pl = find_player(m, text);
			if (pl)
			{
				snprintf(pl->nick, sizeof(pl->nick), "%s", nn);
				if (pl->self)
					snprintf(m->nick, sizeof(m->nick), "%s", nn);
			}
			notify_players(m);
		}
		break;
	}
	case CMD_CTRLR_TAKE_NOTIF: case CMD_CTRLR_DROP_NOTIF: case CMD_CTRLR_DUPE_NOTIF:
		if (plen >= 12)
		{
			char nick[MNP_NICK_MAX];
			size_t k = plen - 12 < sizeof(nick) - 1 ? plen - 12 : sizeof(nick) - 1;
			memcpy(nick, p + 12, k);
			nick[k] = 0;
			mnp_player *pl = find_player(m, nick);
			if (pl)
				pl->mask = get32(p + 4);
			/* taken from the others (the notification names only the taker) */
			if (cmd == CMD_CTRLR_TAKE_NOTIF)
				for (int i = 0; i < m->nplayers; i++)
					if (&m->players[i] != pl)
						m->players[i].mask &= ~get32(p);
			notify_players(m);
		}
		break;
	case CMD_CTRLR_SWAP_NOTIF:
	{
		int a = len & 0xFF, b = (len >> 8) & 0xFF;
		if (a < 32 && b < 32)
			for (int i = 0; i < m->nplayers; i++)
			{
				if (m->players[i].self)
					continue;	/* ours came with CTRL_CHANGE already (swapped twice before) */
				uint32_t v = m->players[i].mask, ba = (v >> a) & 1, bb = (v >> b) & 1;
				v &= ~((1u << a) | (1u << b));
				m->players[i].mask = v | (ba << b) | (bb << a);
			}
		notify_players(m);
		break;
	}
	case CMD_SET_MEDIA:		/* disc changes of Mednafen: nothing for us */
		break;
	default:
		if (cmd < 0x40 && m->cb.command)
			m->cb.command(m->cb.user, cmd);
		break;
	}
}

int mnp_next(mnp *m, uint8_t *frame)
{
	if (!m)
		return MNP_CLOSED;
	for (;;)
	{
		if (m->closed && m->in_len < m->total)
			return MNP_CLOSED;
		if (m->in_len < m->total)
			return MNP_WAIT;
		int cmd = m->in[m->total - 1];
		uint32_t len = get32(m->in);
		uint32_t plen = (cmd & 0x80) ? len : 0;	/* commands from 0x80 carry a payload of that length */
		if (plen > MAX_PAYLOAD)
		{
			fail(m, "The server sent a command too large (%u bytes)", plen);
			return MNP_CLOSED;
		}
		if (m->in_len < m->total + plen)
			return m->closed ? MNP_CLOSED : MNP_WAIT;
		if (cmd == 0)
		{
			if (frame)
				memcpy(frame, m->in, m->frame_size);
		}
		else
			process(m, cmd, len, m->in + m->total, plen);
		size_t used = m->total + plen;
		memmove(m->in, m->in + used, m->in_len - used);
		m->in_len -= used;
		if (cmd == 0)
			return MNP_FRAME;
	}
}

int mnp_send_input(mnp *m, const uint8_t *input)
{
	if (!m || m->closed || !m->joined)
		return -1;
	uint8_t z = 0;
	if (queue(m, &z, 1))
		return -1;
	return m->local_size ? queue(m, input, m->local_size) : 0;
}

size_t mnp_frame_size(const mnp *m) { return m->frame_size; }
size_t mnp_input_size(const mnp *m) { return m->local_size; }
uint32_t mnp_local_mask(const mnp *m) { return m->local_mask; }
int mnp_joined(const mnp *m) { return m && m->joined; }
const char *mnp_error(const mnp *m) { return m->err; }

int mnp_players(const mnp *m, const mnp_player **list)
{
	*list = m->players;
	return m->nplayers;
}

int mnp_text(mnp *m, const char *text)
{
	if (!m->joined || !text || !text[0])
		return -1;
	return send_cmd(m, CMD_TEXT, (uint32_t) strlen(text), text);
}

int mnp_set_nick(mnp *m, const char *nick)
{
	if (!m->joined || !nick || !nick[0])
		return -1;
	return send_cmd(m, CMD_SETNICK, (uint32_t) strlen(nick), nick);
}

int mnp_take(mnp *m, uint32_t mask) { return send_cmd(m, CMD_CTRLR_TAKE, mask, NULL); }
int mnp_drop(mnp *m, uint32_t mask) { return send_cmd(m, CMD_CTRLR_DROP, mask, NULL); }
int mnp_dupe(mnp *m, uint32_t mask) { return send_cmd(m, CMD_CTRLR_DUPE, mask, NULL); }
int mnp_swap(mnp *m, int a, int b) { return send_cmd(m, CMD_CTRLR_SWAP, (uint32_t) ((a & 0xFF) | ((b & 0xFF) << 8)), NULL); }
int mnp_command(mnp *m, int cmd) { return cmd > 0 && cmd < 0x40 ? send_cmd(m, cmd, 0, NULL) : -1; }
int mnp_integrity(mnp *m) { return send_cmd(m, CMD_INTEGRITY, 0, NULL); }

int mnp_ping(mnp *m)
{
	uint8_t t[4];
	put32(t, now_ms());
	return send_cmd(m, CMD_ECHO, 4, t);
}

int mnp_send_state(mnp *m)
{
	void *data = NULL;
	size_t size = 0;
	if (!m->cb.save_state || m->cb.save_state(m->cb.user, &data, &size) != 0 || !data)
		return -1;
	int r = mnp_send_state_data(m, data, size);
	free(data);
	return r;
}

int mnp_send_state_data(mnp *m, const void *data, size_t size)
{
	if (!data || !size)
		return -1;
	uLongf clen = (uLongf) (size + size / 1000 + 64);
	uint8_t *buf = (uint8_t *) malloc(4 + clen);
	int r = -1;
	if (buf)
	{
		put32(buf, (uint32_t) size);
		if (compress2(buf + 4, &clen, (const Bytef *) data, (uLong) size, 7) == Z_OK)
			r = send_cmd(m, CMD_LOADSTATE, (uint32_t) (clen + 4), buf);
		free(buf);
	}
	return r;
}

void mnp_close(mnp *m, const char *message)
{
	if (!m)
		return;
	if (!m->closed && m->connected)
	{
		const char *q = message ? message : "";
		send_cmd(m, CMD_QUIT, (uint32_t) strlen(q), q);
		/* a moment to get it out */
		for (int i = 0; i < 10 && m->out_len && !m->closed; i++)
			mnp_poll(m, 20);
	}
	if (m->s != BAD_SOCK)
		sock_close(m->s);
	free(m->in);
	free(m->out);
	free(m);
}

/* ---- MD5 (RFC 1321) ---- */

static const uint32_t md5_k[64] = {
	0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
	0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
	0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
	0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
	0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
	0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
	0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
	0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391
};
static const uint8_t md5_r[64] = {
	7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
	5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
	4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
	6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
};

static void md5_block(mnp_md5 *c, const uint8_t *p)
{
	uint32_t w[16], a = c->a, b = c->b, cc = c->c, d = c->d;
	for (int i = 0; i < 16; i++)
		w[i] = get32(p + i * 4);
	for (int i = 0; i < 64; i++)
	{
		uint32_t f;
		int g;
		if (i < 16) { f = (b & cc) | (~b & d); g = i; }
		else if (i < 32) { f = (d & b) | (~d & cc); g = (5 * i + 1) & 15; }
		else if (i < 48) { f = b ^ cc ^ d; g = (3 * i + 5) & 15; }
		else { f = cc ^ (b | ~d); g = (7 * i) & 15; }
		uint32_t t = d;
		d = cc;
		cc = b;
		uint32_t x = a + f + md5_k[i] + w[g];
		b = b + ((x << md5_r[i]) | (x >> (32 - md5_r[i])));
		a = t;
	}
	c->a += a;
	c->b += b;
	c->c += cc;
	c->d += d;
}

void mnp_md5_init(mnp_md5 *c)
{
	c->a = 0x67452301;
	c->b = 0xefcdab89;
	c->c = 0x98badcfe;
	c->d = 0x10325476;
	c->len = 0;
}

void mnp_md5_update(mnp_md5 *c, const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *) data;
	size_t have = (size_t) (c->len & 63);
	c->len += len;
	if (have)
	{
		size_t k = 64 - have < len ? 64 - have : len;
		memcpy(c->buf + have, p, k);
		p += k;
		len -= k;
		if (have + k < 64)
			return;
		md5_block(c, c->buf);
	}
	while (len >= 64)
	{
		md5_block(c, p);
		p += 64;
		len -= 64;
	}
	memcpy(c->buf, p, len);
}

void mnp_md5_final(mnp_md5 *c, uint8_t out[16])
{
	uint64_t bits = c->len * 8;
	uint8_t pad[72] = { 0x80 };
	size_t have = (size_t) (c->len & 63);
	size_t n = have < 56 ? 56 - have : 120 - have;
	mnp_md5_update(c, pad, n);
	uint8_t l[8];
	for (int i = 0; i < 8; i++)
		l[i] = (uint8_t) (bits >> (8 * i));
	mnp_md5_update(c, l, 8);
	put32(out, c->a);
	put32(out + 4, c->b);
	put32(out + 8, c->c);
	put32(out + 12, c->d);
}
