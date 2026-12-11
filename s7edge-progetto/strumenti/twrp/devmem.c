#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>

/* devmem ADDR [COUNT]  -> legge COUNT parole a 32 bit; devmem ADDR COUNT w VAL -> scrive */
int main(int argc, char **argv)
{
	uint64_t a, base;
	int n = 1, i, fd;
	volatile uint32_t *p;
	if (argc < 2) return 1;
	a = strtoull(argv[1], 0, 0);
	if (argc > 2) n = atoi(argv[2]);
	fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd < 0) { perror("open /dev/mem"); return 1; }
	base = a & ~0xFFFULL;
	p = mmap(0, ((a & 0xFFF) + n * 4 + 0xFFF) & ~0xFFFULL, PROT_READ | PROT_WRITE, MAP_SHARED, fd, base);
	if (p == MAP_FAILED) { perror("mmap"); return 1; }
	p += (a & 0xFFF) / 4;
	if (argc > 4 && argv[3][0] == 'w') { p[0] = strtoul(argv[4], 0, 0); return 0; }
	for (i = 0; i < n; i++) printf("%08llx: %08x\n", (unsigned long long)(a + i * 4), p[i]);
	return 0;
}
