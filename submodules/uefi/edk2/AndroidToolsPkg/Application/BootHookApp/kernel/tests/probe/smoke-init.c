#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <unistd.h>

static void finish(int success)
{
	puts(success ? "TEST PASS probe smoke" : "TEST FAILED probe smoke");
	reboot(RB_POWER_OFF);
	for (;;)
		pause();
}

#define CHECK(expression) do { if (!(expression)) { perror(#expression); finish(0); } } while (0)

int main(void)
{
	const char *images[] = {"/mnt/vendor/qmcs/abl_a.img", "/mnt/vendor/qmcs/abl_b.img"};
	const char expected[] = "probe must preserve this";
	char actual[sizeof(expected)];
	int descriptor, ready = 0;

	setbuf(stdout, NULL);
	CHECK(!mount("sysfs", "/sys", "sysfs", 0, NULL));
	CHECK(!mount("proc", "/proc", "proc", 0, NULL));
	for (unsigned int index = 0; index < 2; index++) {
		descriptor = open(images[index], O_CREAT | O_EXCL | O_WRONLY, 0600);
		CHECK(descriptor >= 0);
		CHECK(write(descriptor, expected, sizeof(expected)) == sizeof(expected));
		close(descriptor);
	}
	descriptor = open("/ksuota_probe.ko", O_RDONLY);
	CHECK(descriptor >= 0);
	CHECK(!syscall(SYS_finit_module, descriptor, "", 0));
	close(descriptor);
	for (unsigned int attempt = 0; attempt < 50; attempt++) {
		descriptor = open("/sys/module/ksuota_probe/parameters/done", O_RDONLY);
		CHECK(descriptor >= 0);
		CHECK(read(descriptor, actual, 1) == 1);
		close(descriptor);
		if (actual[0] == '1') {
			ready = 1;
			break;
		}
		usleep(100000);
	}
	CHECK(ready);
	CHECK(!syscall(SYS_delete_module, "ksuota_probe", O_NONBLOCK));
	for (unsigned int index = 0; index < 2; index++) {
		descriptor = open(images[index], O_RDONLY);
		CHECK(descriptor >= 0);
		CHECK(read(descriptor, actual, sizeof(actual)) == sizeof(actual));
		CHECK(!memcmp(actual, expected, sizeof(actual)));
		CHECK(read(descriptor, actual, 1) == 0);
		close(descriptor);
	}
	finish(1);
}
