/* libmnp - a client of the Mednafen netplay protocol (protocol 3, mednafen-server 0.5).
   LGPL-2.1-or-later, see LICENSE.

   Written from the protocol as Mednafen 1.32 (src/netplay.cpp) and mednafen-server 0.5.2 use it;
   no code taken from them.

   How the protocol works: the client logs in over TCP with a game id (16 bytes: players with the same
   id are in one game), the number of controllers and their data sizes, the emulator name and a
   nickname. The server ticks at the game's frame rate (set by the first client, SETFPS) and each tick
   sends every client the latest input of every controller - the same stream to all, so the games stay
   in step. Commands come in the same stream, between frames, and must be done exactly there: a state
   to load (LOADSTATE), a request for our state (REQUEST_STATE, for a player who joins), reset /
   power, controller changes, chat.

   Use:
     mnp_connect                      once; then mnp_poll often (socket I/O only)
     mnp_next(m, frame)               reads the stream in order: runs the callbacks of the commands
                                      before the next frame, returns MNP_FRAME with the input of all
                                      controllers, or MNP_WAIT (no frame yet), or MNP_CLOSED
     mnp_send_input(m, input)         our controllers' input, once per frame emulated (before the
                                      mnp_next of that frame), as Mednafen does
   A client that does not emulate (waiting) still calls mnp_next and drops the frames: the server
   drops a client whose queue grows too much. */
#ifndef MNP_MNP_H
#define MNP_MNP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MNP_DEFAULT_PORT 4046
#define MNP_MAX_CONTROLLERS 16
#define MNP_NICK_MAX 128

/* commands from the protocol (only those a user of the library sends or sees) */
enum
{
	MNP_CMD_RESET = 0x01,		/* emulator commands (below 0x40): the server sends them to all */
	MNP_CMD_POWER = 0x02,
	MNP_CMD_LOADSTATE = 0x80,
	MNP_CMD_REQUEST_STATE = 0x81
};

typedef struct mnp mnp;

typedef struct mnp_login
{
	uint8_t gameid[16];
	const char *password;			/* NULL or "": none (the server's password, MD5 sent) */
	int controllers;			/* 1..16 */
	uint8_t controller_size[MNP_MAX_CONTROLLERS];	/* bytes of input of each */
	uint8_t controller_type[MNP_MAX_CONTROLLERS];	/* the server only compares them */
	int local_players;			/* how many controllers we want (the server gives free ones) */
	const char *nick;
	const char *emulator;			/* up to 64 bytes; players of one game must have the same */
	uint32_t fps;				/* frames a second, 8.24 fixed point (60 << 24): SETFPS */
} mnp_login;

typedef struct mnp_player
{
	char nick[MNP_NICK_MAX];
	uint32_t mask;				/* controllers (bit 0 = controller 1); 0: watching */
	int self;
} mnp_player;

typedef struct mnp_callbacks
{
	void *user;
	/* chat (nick = who) or a message of the server (nick = NULL); text is the bytes sent (UTF-8 for
	   Gens64; Mednafen sends what was typed) */
	void (*text)(void *user, const char *nick, const char *text);
	/* the players or their controllers changed (joined, left, nick, take / drop / swap); our own
	   controllers: mnp_local_mask */
	void (*players)(void *user);
	/* our state, as one block (the library compresses it): *data from malloc, freed by the library */
	int (*save_state)(void *user, void **data, size_t *size);
	/* a state to load now, before the next frame (every client gets it, the sender too) */
	int (*load_state)(void *user, const void *data, size_t size);
	/* an emulator command (reset, power; below 0x40) */
	void (*command)(void *user, int cmd);
	/* INTEGRITY: the MD5 of our state, sent to the server (it only writes them to its log) */
	int (*state_md5)(void *user, uint8_t md5[16]);
	/* a round trip measured by mnp_ping */
	void (*ping)(void *user, unsigned ms);
} mnp_callbacks;

enum { MNP_CLOSED = -1, MNP_WAIT = 0, MNP_FRAME = 1 };

/* Starts connecting (the name is resolved now). NULL: could not (reason in err). */
mnp *mnp_connect(const char *host, int port, const mnp_login *login, const mnp_callbacks *cb,
	char *err, size_t err_size);
/* Socket work: connects, sends what waits, reads what came. timeout_ms: wait for the socket that
   long (0: not at all). Returns MNP_CLOSED when the connection is over. */
int mnp_poll(mnp *m, int timeout_ms);
int mnp_next(mnp *m, uint8_t *frame);	/* frame: mnp_frame_size bytes */
int mnp_send_input(mnp *m, const uint8_t *input);	/* mnp_input_size bytes */
size_t mnp_frame_size(const mnp *m);	/* all controllers */
size_t mnp_input_size(const mnp *m);	/* ours (changes with the controllers we have) */
uint32_t mnp_local_mask(const mnp *m);
int mnp_joined(const mnp *m);		/* logged in, in the game */
const char *mnp_error(const mnp *m);	/* why it closed */
int mnp_players(const mnp *m, const mnp_player **list);
/* commands */
int mnp_text(mnp *m, const char *text);
int mnp_set_nick(mnp *m, const char *nick);
int mnp_take(mnp *m, uint32_t mask);	/* take controllers from others */
int mnp_drop(mnp *m, uint32_t mask);
int mnp_dupe(mnp *m, uint32_t mask);	/* share controllers */
int mnp_swap(mnp *m, int a, int b);	/* controllers 0..15 */
int mnp_send_state(mnp *m);		/* our state to all (save_state is called now) */
int mnp_send_state_data(mnp *m, const void *data, size_t size);	/* this state to all */
int mnp_command(mnp *m, int cmd);	/* reset / power to all */
int mnp_integrity(mnp *m);
int mnp_ping(mnp *m);
/* Closes (QUIT with the message, if connected) and frees. */
void mnp_close(mnp *m, const char *message);

/* MD5 (RFC 1321): the game id is the MD5 of the game, Mednafen's way */
typedef struct mnp_md5
{
	uint32_t a, b, c, d;
	uint64_t len;
	uint8_t buf[64];
} mnp_md5;
void mnp_md5_init(mnp_md5 *c);
void mnp_md5_update(mnp_md5 *c, const void *data, size_t len);
void mnp_md5_final(mnp_md5 *c, uint8_t out[16]);

#ifdef __cplusplus
}
#endif

#endif
