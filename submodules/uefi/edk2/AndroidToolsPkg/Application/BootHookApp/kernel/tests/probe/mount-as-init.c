#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	const char domain[] = "u:r:init:s0";
	char actual[128] = {0};
	char *options, *data, *cursor, *option;
	unsigned long flags = 0;
	int descriptor;
	ssize_t length;

	if (argc != 4 || geteuid() != 0) {
		fprintf(stderr, "Usage (root): %s SOURCE TARGET VFAT_OPTIONS\n", argv[0]);
		return 1;
	}
	options = strdup(argv[3]);
	data = calloc(strlen(argv[3]) + 1, 1);
	if (!options || !data)
		return 1;
	cursor = options;
	while ((option = strsep(&cursor, ","))) {
		if (!strcmp(option, "rw"))
			continue;
		if (!strcmp(option, "nosuid"))
			flags |= MS_NOSUID;
		else if (!strcmp(option, "nodev"))
			flags |= MS_NODEV;
		else if (!strcmp(option, "noatime"))
			flags |= MS_NOATIME;
		else {
			if (*data)
				strcat(data, ",");
			strcat(data, option);
		}
	}
	descriptor = open("/proc/self/attr/current", O_WRONLY | O_CLOEXEC);
	if (descriptor < 0) {
		perror("open current context");
		return 1;
	}
	length = write(descriptor, domain, sizeof(domain));
	close(descriptor);
	if (length != sizeof(domain)) {
		perror("set init context");
		return 1;
	}
	descriptor = open("/proc/self/attr/current", O_RDONLY | O_CLOEXEC);
	if (descriptor < 0) {
		perror("read current context");
		return 1;
	}
	length = read(descriptor, actual, sizeof(actual) - 1);
	close(descriptor);
	if (length < 0 || strcmp(actual, domain)) {
		fprintf(stderr, "Unexpected mount context: %s\n", actual);
		return 1;
	}
	printf("MOUNT caller context=%s\n", actual);
	if (mount(argv[1], argv[2], "vfat", flags, data)) {
		perror("mount as init");
		return 1;
	}
	free(data);
	free(options);
	return 0;
}
