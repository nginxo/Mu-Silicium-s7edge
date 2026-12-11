#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <unistd.h>

/* i2crd BUS ADDR REG [FLAGS]  : lettura con transazione combinata (restart). FLAGS: 10 = indirizzo a 10 bit */
int main(int argc, char **argv)
{
	char dev[32];
	int fd;
	unsigned char reg, val = 0;
	struct i2c_msg m[2];
	struct i2c_rdwr_ioctl_data d;
	int ten = argc > 4 && atoi(argv[4]) == 10;

	if (argc < 4) return 1;
	snprintf(dev, sizeof dev, "/dev/i2c-%s", argv[1]);
	fd = open(dev, O_RDWR);
	if (fd < 0) { perror("open"); return 1; }
	reg = strtol(argv[3], 0, 0);
	m[0].addr = strtol(argv[2], 0, 0); m[0].flags = ten ? I2C_M_TEN : 0; m[0].len = 1; m[0].buf = &reg;
	m[1].addr = m[0].addr; m[1].flags = (ten ? I2C_M_TEN : 0) | I2C_M_RD; m[1].len = 1; m[1].buf = &val;
	d.msgs = m; d.nmsgs = 2;
	if (ten) ioctl(fd, I2C_TENBIT, 1);
	if (ioctl(fd, I2C_RDWR, &d) < 0) { perror("rdwr"); return 1; }
	printf("%02x\n", val);
	return 0;
}
