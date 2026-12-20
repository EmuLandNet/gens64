// gens64: opening the port of our own netplay server on the router, so that players from the Internet
// reach it: UPnP IGD (miniupnpc), else NAT-PMP (libnatpmp; also the PCP of newer routers answers it).
// All of it in a thread of its own (discovery takes a few seconds); its lines go to the netplay log.
// The mapping is removed when the server stops; a mapping with a lease is renewed while it runs.
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#endif

#include "miniupnpc.h"
#include "upnpcommands.h"
#include "upnperrors.h"
#include "natpmp.h"

#include "fltk_netplay_nat.h"
#include "fltk_lang.h"

static int nat_port;
static void (*nat_log)(void *, const char *);
static void *nat_user;
static volatile int nat_stop;
static bool nat_running;

// what is open, for the removal
static int mapped;			// 0 nothing, 1 UPnP, 2 NAT-PMP
static std::string upnp_control, upnp_service;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
	char b[600];
	va_list a;
	va_start(a, fmt);
	vsnprintf(b, sizeof(b), fmt, a);
	va_end(a);
	if (nat_log)
		nat_log(nat_user, b);
}

// a problem (20.12: shown in red): the line starts with \1
static void warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void warn(const char *fmt, ...)
{
	char b[600];
	b[0] = '\1';
	va_list a;
	va_start(a, fmt);
	vsnprintf(b + 1, sizeof(b) - 1, fmt, a);
	va_end(a);
	if (nat_log)
		nat_log(nat_user, b);
}

static void sleep_ms(int ms)
{
#ifdef _WIN32
	Sleep(ms);
#else
	usleep(ms * 1000);
#endif
}

// an address that the Internet does not route (the router's "public" address behind the provider's NAT)
static bool not_public(const char *ip)
{
	unsigned a, b, c, d;
	if (sscanf(ip, "%u.%u.%u.%u", &a, &b, &c, &d) != 4)
		return true;
	return a == 0 || a == 10 || a == 127 || (a == 100 && (b & 0xC0) == 64) || (a == 169 && b == 254) ||
		(a == 172 && (b & 0xF0) == 16) || (a == 192 && b == 168) || a >= 224;
}

// our address in the local network: the one a UDP socket "connected" outside would use (nothing is sent)
static std::string local_address(void)
{
	std::string r;
	int s = (int) socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return r;
	sockaddr_in to;
	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_port = htons(9);
	to.sin_addr.s_addr = htonl(0xC6336401);	// 198.51.100.1 (TEST-NET-2)
	if (connect(s, (sockaddr *) &to, sizeof(to)) == 0)
	{
		sockaddr_in me;
		socklen_t len = sizeof(me);
		if (getsockname(s, (sockaddr *) &me, &len) == 0)
			r = inet_ntoa(me.sin_addr);
	}
#ifdef _WIN32
	closesocket(s);
#else
	close(s);
#endif
	return r;
}

static void say_cgnat(const char *wan)
{
	warn(tr("The router's address on the Internet side, %s, is not a public one: the provider puts the router behind its "
		"own NAT, and players from the Internet cannot reach your server even with the port open. Play on a public "
		"server, or let a player with a public address run the server."), wan);
}

// ---------------------------------------------------------------------------------------------------
// UPnP

static bool upnp_open(std::string &wan_out, int &lease_out)
{
	int err = 0;
	UPNPDev *devs = upnpDiscover(2000, NULL, NULL, UPNP_LOCAL_PORT_ANY, 0, 2, &err);
	if (!devs)
		return false;
	UPNPUrls urls;
	IGDdatas data;
	char lan[64] = "", wan[64] = "";
	int igd = UPNP_GetValidIGD(devs, &urls, &data, lan, sizeof(lan), wan, sizeof(wan));
	freeUPNPDevlist(devs);
	if (igd == UPNP_NO_IGD)
		return false;
	bool ok = false;
	if (igd == UPNP_CONNECTED_IGD || igd == UPNP_PRIVATEIP_IGD)
	{
		char port[16], ext[64] = "";
		snprintf(port, sizeof(port), "%d", nat_port);
		static const char *leases[2] = { "0", "7200" };	// permanent; some routers take only a limited lease
		int r = -1, l;
		for (l = 0; l < 2; l++)
		{
			r = UPNP_AddPortMapping(urls.controlURL, data.first.servicetype, port, port, lan, "Gens64 netplay", "TCP",
				NULL, leases[l]);
			if (r == UPNPCOMMAND_SUCCESS || r == 718)	// 718: the port is mapped to someone else
				break;
		}
		if (r == UPNPCOMMAND_SUCCESS)
		{
			ok = true;
			mapped = 1;
			lease_out = l ? 7200 : 0;
			upnp_control = urls.controlURL;
			upnp_service = data.first.servicetype;
			if (UPNP_GetExternalIPAddress(urls.controlURL, data.first.servicetype, ext) == UPNPCOMMAND_SUCCESS && ext[0])
				wan_out = ext;
			else
				wan_out = wan;
		}
		else if (r == 718)
			warn(tr("UPnP: the router already gives TCP port %d to another computer: choose another port for the server."),
				nat_port);
		else
			warn(tr("UPnP: the router refused to open the port (%d %s)."), r, strupnperror(r) ? strupnperror(r) : "");
	}
	else
		warn(tr("UPnP: the router answered, but is not connected to the Internet."));
	FreeUPNPUrls(&urls);
	return ok;
}

static bool upnp_renew(void)
{
	char port[16];
	snprintf(port, sizeof(port), "%d", nat_port);
	std::string lan = local_address();
	return UPNP_AddPortMapping(upnp_control.c_str(), upnp_service.c_str(), port, port, lan.c_str(), "Gens64 netplay",
		"TCP", NULL, "7200") == UPNPCOMMAND_SUCCESS;
}

static void upnp_close(void)
{
	char port[16];
	snprintf(port, sizeof(port), "%d", nat_port);
	UPNP_DeletePortMapping(upnp_control.c_str(), upnp_service.c_str(), port, "TCP", NULL);
}

// ---------------------------------------------------------------------------------------------------
// NAT-PMP: the request, then the answer within ms (libnatpmp itself would retry for a minute)

static int natpmp_wait(natpmp_t *n, natpmpresp_t *resp, int ms)
{
	int r = NATPMP_TRYAGAIN;
	for (int waited = 0; waited < ms && r == NATPMP_TRYAGAIN; waited += 250)
	{
		fd_set fds;
		FD_ZERO(&fds);
		FD_SET(n->s, &fds);
		timeval tv = { 0, 250000 };
		select((int) n->s + 1, &fds, NULL, NULL, &tv);
		r = readnatpmpresponseorretry(n, resp);
	}
	return r;
}

static bool natpmp_map(int lifetime, std::string *wan)
{
	natpmp_t n;
	if (initnatpmp(&n, 0, 0) < 0)
		return false;
	natpmpresp_t resp;
	bool ok = false;
	if (wan && sendpublicaddressrequest(&n) >= 0 && natpmp_wait(&n, &resp, 2000) >= 0 &&
		resp.type == NATPMP_RESPTYPE_PUBLICADDRESS)
		*wan = inet_ntoa(resp.pnu.publicaddress.addr);
	if (sendnewportmappingrequest(&n, NATPMP_PROTOCOL_TCP, (uint16_t) nat_port, (uint16_t) nat_port, lifetime) >= 0 &&
		natpmp_wait(&n, &resp, 2000) >= 0 && resp.type == NATPMP_RESPTYPE_TCPPORTMAPPING)
		ok = lifetime == 0 || resp.pnu.newportmapping.mappedpublicport == nat_port;
	closenatpmp(&n);
	return ok;
}

// ---------------------------------------------------------------------------------------------------

static void nat_work(void)
{
#ifdef _WIN32
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
	std::string lan = local_address(), wan;
	int lease = 0;
	const char *how = NULL;
	if (upnp_open(wan, lease))
		how = "UPnP";
	else if (!nat_stop && natpmp_map(7200, &wan))
	{
		how = "NAT-PMP";
		mapped = 2;
		lease = 7200;
	}
	if (nat_stop)
		;
	else if (how)
	{
		if (wan.empty())
			say(tr("TCP port %d is open on the router (%s). Players from the Internet connect to your Internet address, "
				"port %d."), nat_port, how, nat_port);
		else if (not_public(wan.c_str()))
		{
			say(tr("TCP port %d is open on the router (%s)."), nat_port, how);
			say_cgnat(wan.c_str());
		}
		else
			say(tr("TCP port %d is open on the router (%s). Players from the Internet connect to %s:%d"), nat_port, how,
				wan.c_str(), nat_port);
	}
	else
		warn(tr("The port could not be opened on the router by itself (no UPnP or NAT-PMP, or they are off): for players "
			"from the Internet open TCP port %d on the router by hand (to %s), or play on a public server."), nat_port,
			lan.empty() ? tr("this computer") : lan.c_str());
	if (!lan.empty() && !nat_stop)
		say(tr("Players in your local network connect to %s:%d"), lan.c_str(), nat_port);
	// a lease: renew it every hour while the server runs
	for (int s = 0; lease && !nat_stop; s++)
	{
		sleep_ms(1000);
		if (s >= 3600)
		{
			s = 0;
			bool ok = mapped == 1 ? upnp_renew() : natpmp_map(7200, NULL);
			if (!ok)
				warn(tr("The router did not renew the opened port."));
		}
	}
}

#ifdef _WIN32
static HANDLE nat_thread;
static DWORD WINAPI nat_proc(void *) { nat_work(); return 0; }
#else
static pthread_t nat_thread;
static void *nat_proc(void *) { nat_work(); return NULL; }
#endif

void Nat_Open_Port(int port, void (*log)(void *user, const char *line), void *user)
{
	Nat_Close_Port();
	nat_port = port;
	nat_log = log;
	nat_user = user;
	nat_stop = 0;
	mapped = 0;
#ifdef _WIN32
	nat_thread = CreateThread(NULL, 0, nat_proc, NULL, 0, NULL);
	nat_running = nat_thread != NULL;
#else
	nat_running = pthread_create(&nat_thread, NULL, nat_proc, NULL) == 0;
#endif
}

void Nat_Close_Port(void)
{
	if (!nat_running)
		return;
	nat_stop = 1;
#ifdef _WIN32
	WaitForSingleObject(nat_thread, INFINITE);
	CloseHandle(nat_thread);
#else
	pthread_join(nat_thread, NULL);
#endif
	nat_running = false;
	if (mapped == 1)
		upnp_close();
	else if (mapped == 2)
		natpmp_map(0, NULL);	// lifetime 0: removed
	mapped = 0;
}
