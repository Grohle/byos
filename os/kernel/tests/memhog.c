// SPDX-License-Identifier: GPL-2.0
// K1 zram test: allocate N MiB of anonymous memory filled with partly
// compressible data (like heap pages: some random bytes, the rest repetitive),
// touch it twice so pages go out to swap and come back, and verify every
// page. Exit 0 = all data intact. Usage: memhog <MiB> [passes]
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE 4096u
#define CHUNK (1u << 20)

static uint32_t xs(uint32_t *s)
{
	uint32_t x = *s;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return *s = x;
}

// fill one page: 1/4 pseudo-random words from a per-page seed, 3/4 the seed
// itself (~3:1 for lz4, about what heap pages give)
static void fill(uint32_t *p, uint32_t seed)
{
	uint32_t s = seed * 2654435761u + 1;
	unsigned i;
	for (i = 0; i < PAGE / 4; i++)
		p[i] = (i % 4 == 0) ? xs(&s) : seed;
}

static int check(const uint32_t *p, uint32_t seed)
{
	uint32_t s = seed * 2654435761u + 1;
	unsigned i;
	for (i = 0; i < PAGE / 4; i++) {
		uint32_t want = (i % 4 == 0) ? xs(&s) : seed;
		if (p[i] != want)
			return 0;
	}
	return 1;
}

int main(int argc, char **argv)
{
	unsigned mib = argc > 1 ? (unsigned)atoi(argv[1]) : 64;
	unsigned passes = argc > 2 ? (unsigned)atoi(argv[2]) : 2;
	unsigned n, pass, bad = 0;
	char **chunk = calloc(mib, sizeof(*chunk));

	if (!chunk)
		return 2;
	for (n = 0; n < mib; n++) {
		chunk[n] = malloc(CHUNK);
		if (!chunk[n]) {
			printf("memhog: malloc failed at %u MiB\n", n);
			return 2;
		}
		for (unsigned o = 0; o < CHUNK; o += PAGE)
			fill((uint32_t *)(chunk[n] + o), n * (CHUNK / PAGE) + o / PAGE);
	}
	printf("memhog: %u MiB written\n", mib);
	fflush(stdout);
	for (pass = 0; pass < passes; pass++) {
		for (n = 0; n < mib; n++)
			for (unsigned o = 0; o < CHUNK; o += PAGE)
				if (!check((uint32_t *)(chunk[n] + o), n * (CHUNK / PAGE) + o / PAGE))
					bad++;
		printf("memhog: pass %u verified, %u bad pages\n", pass + 1, bad);
		fflush(stdout);
	}
	return bad ? 1 : 0;
}
