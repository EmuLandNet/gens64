/* libmnp - console test client. LGPL-2.1-or-later, see LICENSE.

   mnp_test HOST PORT NICK FRAMES [options]
     --key KEY        game key (the game id is the MD5 of "mnp_test" + KEY)
     --state-at N     send our state to all at our frame N
     --say TEXT       chat once joined
     --take MASK      take controllers once joined
     --swap A,B       swap controllers A and B (0-based) at frame 200

   A "game": its state is a frame counter and a running hash of all frames received. Every frame the
   input of each local controller is 2 bytes from the nick and the counter. Each frame goes to
   NICK.frames as "counter hash input-hex", so the files of two players can be compared over the
   counters both have: they must be the same, also after a player joined late (he gets the state the
   server asks from another player) or a state was loaded. */
#include "mnp/mnp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct game
{
	uint32_t counter;
	uint32_t hash;
	const char *nick;
} game;

static void cb_text(void *u, const char *nick, const char *text)
{
	game *g = (game *) u;
	printf("[%s] %s%s%s\n", g->nick, nick ? nick : "*", nick ? ": " : " ", text);
}

static void cb_players(void *u)
{
	(void) u;
}

static int cb_save(void *u, void **data, size_t *size)
{
	game *g = (game *) u;
	uint32_t *p = (uint32_t *) malloc(4096);	/* a bit of bulk, to see compression work */
	memset(p, 0x5A, 4096);
	p[0] = g->counter;
	p[1] = g->hash;
	*data = p;
	*size = 4096;
	printf("[%s] state sent at counter %u\n", g->nick, g->counter);
	return 0;
}

static int cb_load(void *u, const void *data, size_t size)
{
	game *g = (game *) u;
	if (size != 4096)
		return -1;
	const uint32_t *p = (const uint32_t *) data;
	g->counter = p[0];
	g->hash = p[1];
	printf("[%s] state loaded: counter %u\n", g->nick, g->counter);
	return 0;
}

static void cb_command(void *u, int cmd)
{
	game *g = (game *) u;
	printf("[%s] command %d at counter %u\n", g->nick, cmd, g->counter);
}

static int cb_md5(void *u, uint8_t md5[16])
{
	game *g = (game *) u;
	mnp_md5 c;
	mnp_md5_init(&c);
	mnp_md5_update(&c, &g->counter, 4);
	mnp_md5_update(&c, &g->hash, 4);
	mnp_md5_final(&c, md5);
	return 0;
}

static void cb_ping(void *u, unsigned ms)
{
	printf("[%s] ping %u ms\n", ((game *) u)->nick, ms);
}

int main(int argc, char **argv)
{
	if (argc < 5)
	{
		fprintf(stderr, "mnp_test HOST PORT NICK FRAMES [--key K] [--state-at N] [--say T] [--take M] [--swap A,B]\n");
		return 2;
	}
	const char *host = argv[1], *nick = argv[3], *key = "", *say = NULL;
	int port = atoi(argv[2]), frames = atoi(argv[4]), state_at = -1, swap_a = -1, swap_b = -1;
	uint32_t take = 0;
	for (int i = 5; i + 1 < argc; i += 2)
	{
		if (!strcmp(argv[i], "--key")) key = argv[i + 1];
		else if (!strcmp(argv[i], "--state-at")) state_at = atoi(argv[i + 1]);
		else if (!strcmp(argv[i], "--say")) say = argv[i + 1];
		else if (!strcmp(argv[i], "--take")) take = (uint32_t) strtoul(argv[i + 1], NULL, 0);
		else if (!strcmp(argv[i], "--swap")) sscanf(argv[i + 1], "%d,%d", &swap_a, &swap_b);
	}

	game g = { 0, 0x12345678, nick };
	mnp_login l;
	memset(&l, 0, sizeof(l));
	mnp_md5 c;
	mnp_md5_init(&c);
	mnp_md5_update(&c, "mnp_test", 8);
	mnp_md5_update(&c, key, strlen(key));
	mnp_md5_final(&c, l.gameid);
	l.controllers = 2;
	l.controller_size[0] = l.controller_size[1] = 2;
	l.controller_type[0] = l.controller_type[1] = 1;
	l.local_players = 1;
	l.nick = nick;
	l.emulator = "mnp_test 1";
	l.fps = 60u << 24;
	mnp_callbacks cb = { &g, cb_text, cb_players, cb_save, cb_load, cb_command, cb_md5, cb_ping };
	char err[256];
	mnp *m = mnp_connect(host, port, &l, &cb, err, sizeof(err));
	if (!m)
	{
		fprintf(stderr, "%s\n", err);
		return 1;
	}
	char fn[256];
	snprintf(fn, sizeof(fn), "%s.frames", nick);
	FILE *out = fopen(fn, "w");
	uint8_t frame[64], input[64];
	int done = 0, said = 0, local = 0, pinged = 0;
	while (local < frames)
	{
		if (mnp_poll(m, 5) == MNP_CLOSED)
			break;
		if (!mnp_joined(m))
		{
			mnp_next(m, frame);	/* messages before joining */
			continue;
		}
		if (!said)
		{
			said = 1;
			if (say)
				mnp_text(m, say);
			if (take)
				mnp_take(m, take);
			mnp_ping(m);
		}
		/* one frame: our input, then the frame from the server */
		size_t n = mnp_input_size(m);
		for (size_t i = 0; i < n; i++)
			input[i] = (uint8_t) (nick[i % strlen(nick)] + g.counter * (i + 1));
		mnp_send_input(m, input);
		int r;
		while ((r = mnp_next(m, frame)) == MNP_WAIT)
			if (mnp_poll(m, 5) == MNP_CLOSED)
				break;
		if (r != MNP_FRAME)
			break;
		for (size_t i = 0; i < mnp_frame_size(m); i++)
			g.hash = g.hash * 31 + frame[i];
		g.counter++;
		local++;
		fprintf(out, "%u %08x", g.counter, g.hash);
		for (size_t i = 0; i < mnp_frame_size(m); i++)
			fprintf(out, " %02x", frame[i]);
		fprintf(out, "\n");
		if (local == state_at)
			mnp_send_state(m);
		if (local == 200 && swap_a >= 0)
			mnp_swap(m, swap_a, swap_b);
		if (local == 100 && !pinged)
		{
			pinged = 1;
			mnp_integrity(m);
		}
		done = local;
	}
	const mnp_player *pl;
	int np = mnp_players(m, &pl);
	printf("[%s] %d frames, counter %u, mask %x, players:", nick, done, g.counter, mnp_local_mask(m));
	for (int i = 0; i < np; i++)
		printf(" %s=%x%s", pl[i].nick, pl[i].mask, pl[i].self ? "(me)" : "");
	printf("\n");
	if (mnp_error(m)[0])
		printf("[%s] closed: %s\n", nick, mnp_error(m));
	fclose(out);
	mnp_close(m, "bye");
	return 0;
}
