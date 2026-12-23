#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <unistd.h>

int main(void)
{
	int failures = 0;

	setbuf(stdout, NULL);
	if (mount("proc", "/proc", "proc", 0, NULL)) {
		perror("mount proc");
		failures++;
	}
	for (int descriptor = 0; descriptor < 64; descriptor++) {
		int flags = fcntl(descriptor, F_GETFD);

		if (flags < 0 && errno != EBADF)
			failures++;
		if (descriptor < 3) {
			if (flags < 0)
				failures++;
			continue;
		}
		if (flags >= 0) {
			char path[64], target[256] = {0};
			ssize_t length;

			snprintf(path, sizeof(path), "/proc/self/fd/%d", descriptor);
			length = readlink(path, target, sizeof(target) - 1);
			printf("LOADER FD LEAK fd=%d flags=%d target=%s\n", descriptor,
			       flags, length >= 0 ? target : "unavailable");
			failures++;
		}
	}
	puts(failures ? "TEST FAILED loader FD inheritance" : "TEST PASS loader FD inheritance");
	reboot(RB_POWER_OFF);
	for (;;)
		pause();
}
