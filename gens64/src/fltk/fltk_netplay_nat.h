// gens64: the port of our own netplay server on the router (UPnP IGD / NAT-PMP), fltk_netplay_nat.cpp
#ifndef FLTK_NETPLAY_NAT_H
#define FLTK_NETPLAY_NAT_H

// in a thread: open TCP port on the router; what came of it goes to log (from that thread)
void Nat_Open_Port(int port, void (*log)(void *user, const char *line), void *user);
// waits for the thread (a few seconds at most) and removes the mapping
void Nat_Close_Port(void);

#endif
