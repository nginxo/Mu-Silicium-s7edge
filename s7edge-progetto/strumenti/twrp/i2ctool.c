#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* i2ctool BUS ADDR r REG [N]   |   i2ctool BUS ADDR w REG VAL */
int main(int argc, char **argv)
{
	char dev[32];
	int fd, i, n = 1;
	unsigned char buf[256];
	if (argc < 5) { fprintf(stderr, "uso: bus addr r|w reg [n|val]\n"); return 1; }
	snprintf(dev, sizeof dev, "/dev/i2c-%s", argv[1]);
	fd = open(dev, O_RDWR);
	if (fd < 0) { perror("open"); return 1; }
	if (ioctl(fd, 0x0706, strtol(argv[2], 0, 0)) < 0) { perror("slave"); return 1; }
	buf[0] = strtol(argv[4], 0, 0);
	if (argv[3][0] == 'w') {
		buf[1] = strtol(argv[5], 0, 0);
		if (write(fd, buf, 2) != 2) { perror("write"); return 1; }
		return 0;
	}
	if (argc > 5) n = strtol(argv[5], 0, 0);
	if (write(fd, buf, 1) != 1) { perror("write"); return 1; }
	if (read(fd, buf, n) != n) { perror("read"); return 1; }
	for (i = 0; i < n; i++) printf("%02x%c", buf[i], (i % 16 == 15 || i == n - 1) ? '\n' : ' ');
	return 0;
}
