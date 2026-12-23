#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/loop.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

#define IMAGE_SIZE (4 * 1024 * 1024)
#define CHECK(call) do { if ((call) < 0) fail(#call); } while (0)
#define REQUIRE(condition) do { if (!(condition)) fail(#condition); } while (0)

static const char *nodes[] = {"/dev/block/loop0p1", "/dev/block/loop0p2"};
static const char *backups[] = {"/dev/block/.loop0p1.bak", "/dev/block/.loop0p2.bak"};
static const char *images[] = {"/mnt/vendor/qmcs/init_boot_a.img", "/mnt/vendor/qmcs/init_boot_b.img"};
static struct stat originals[2];
static const char *labels[] = {"u:object_r:ota_block_a:s0", "u:object_r:ota_block_b:s0"};

static void fail(const char *action)
{
	printf("TEST FAILED %s: %s\n", action, strerror(errno));
	reboot(RB_POWER_OFF);
	for (;;)
		pause();
}

static int read_number(const char *path)
{
	FILE *entry = fopen(path, "r");
	int value;

	REQUIRE(entry && fscanf(entry, "%d", &value) == 1);
	fclose(entry);
	return value;
}

static int module_state(void)
{
	return read_number("/sys/module/ksuota2/parameters/state");
}

static void load_module(void)
{
	pid_t child = fork();
	int status;

	CHECK(child);
	if (!child) {
		execl("/module-loader", "module-loader", NULL);
		_exit(127);
	}
	REQUIRE(waitpid(child, &status, 0) == child);
	REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void load_policy(void)
{
	struct stat metadata;
	void *policy;
	int source, target;

	if (mkdir("/sys/fs/selinux", 0755))
		REQUIRE(errno == EEXIST);
	CHECK(mount("selinuxfs", "/sys/fs/selinux", "selinuxfs", 0, NULL));
	source = open("/policy", O_RDONLY);
	CHECK(source);
	CHECK(fstat(source, &metadata));
	policy = malloc(metadata.st_size);
	REQUIRE(policy);
	REQUIRE(read(source, policy, metadata.st_size) == metadata.st_size);
	close(source);
	target = open("/sys/fs/selinux/load", O_WRONLY);
	CHECK(target);
	REQUIRE(write(target, policy, metadata.st_size) == metadata.st_size);
	close(target);
	free(policy);
	REQUIRE(read_number("/sys/fs/selinux/enforce") == 1);
	puts("TEST SELinux enforcing; kernel domain has no blk_file rename permission");
}

static void make_node(const char *name, const char *path)
{
	char location[256];
	unsigned int major_id, minor_id;
	FILE *entry;

	snprintf(location, sizeof(location), "/sys/class/block/%s/dev", name);
	entry = fopen(location, "r");
	REQUIRE(entry && fscanf(entry, "%u:%u", &major_id, &minor_id) == 2);
	fclose(entry);
	CHECK(mknod(path, S_IFBLK | 0600, makedev(major_id, minor_id)));
}

static int attach_loop(const char *node, const char *image, unsigned int block_size,
		       unsigned int flags)
{
	int file = open(image, O_RDWR);
	int loop = open(node, O_RDWR);
	struct loop_config config = {.fd = file, .block_size = block_size,
		.info.lo_flags = flags};

	CHECK(file);
	CHECK(loop);
	CHECK(ioctl(loop, LOOP_CONFIGURE, &config));
	close(file);
	return loop;
}

static void check_label(const char *path, const char *expected)
{
	char context[256] = {0};
	ssize_t length = getxattr(path, "security.selinux", context, sizeof(context));

	CHECK(length);
	REQUIRE((size_t)length == strlen(expected) + 1);
	REQUIRE(!strcmp(context, expected));
}

/* This enforcing domain can open the original labels but not generic nodes. */
static void verify_ota_access(void)
{
	pid_t child = fork();
	int status;

	CHECK(child);
	if (!child) {
		const char context[] = "u:r:ota:s0";
		char data[4096];
		int attr = open("/proc/self/attr/current", O_WRONLY);
		int fd;

		if (attr < 0 || write(attr, context, sizeof(context) - 1) != sizeof(context) - 1)
			_exit(10);
		close(attr);
		fd = open("/dev/block/loop0", O_RDWR);
		if (fd >= 0 || errno != EACCES)
			_exit(11);
		for (unsigned int index = 0; index < 2; index++) {
			fd = open(nodes[index], O_RDWR);
			if (fd < 0 || pread(fd, data, sizeof(data), 16384) != sizeof(data) ||
			    pwrite(fd, data, sizeof(data), 16384) != sizeof(data))
				_exit(12 + index);
			close(fd);
		}
		_exit(0);
	}
	REQUIRE(waitpid(child, &status, 0) == child);
	if (!WIFEXITED(status) || WEXITSTATUS(status))
		printf("TEST OTA domain child status=%d\n", status);
	REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	REQUIRE(read_number("/sys/fs/selinux/enforce") == 1);
	puts("TEST enforcing OTA domain denied generic block node; both labeled frontends allow read/write");
}

static void unchanged(void)
{
	struct stat info;

	for (unsigned int index = 0; index < 2; index++) {
		CHECK(stat(nodes[index], &info));
		REQUIRE(info.st_rdev == originals[index].st_rdev);
		REQUIRE(info.st_ino == originals[index].st_ino);
		REQUIRE(info.st_mode == originals[index].st_mode);
		REQUIRE(info.st_uid == originals[index].st_uid && info.st_gid == originals[index].st_gid);
		check_label(nodes[index], labels[index]);
	}
}

static void protected_nodes(void)
{
	struct stat info;

	for (unsigned int index = 0; index < 2; index++) {
		CHECK(stat(backups[index], &info));
		REQUIRE(info.st_rdev == originals[index].st_rdev && info.st_ino == originals[index].st_ino);
		REQUIRE(info.st_mode == originals[index].st_mode);
		REQUIRE(info.st_uid == originals[index].st_uid && info.st_gid == originals[index].st_gid);
		check_label(backups[index], labels[index]);
	}
}

static void hidden_nodes(void)
{
	struct stat info;

	protected_nodes();
	for (unsigned int index = 0; index < 2; index++)
		REQUIRE(stat(nodes[index], &info) == -1 && errno == ENOENT);
}

static void wait_stage(const char *name, int expected)
{
	char path[128];

	snprintf(path, sizeof(path), "/sys/module/ksuota2/parameters/%s", name);
	for (unsigned int attempt = 0; attempt < 100; attempt++) {
		int value = read_number(path);

		if (value == expected)
			return;
		REQUIRE(value != 3);
		usleep(100000);
	}
	fail(name);
}

static void hook_detached(void)
{
	for (unsigned int attempt = 0; attempt < 100; attempt++) {
		char value = 0;
		int file = open("/sys/module/ksuota2/parameters/hook_active", O_RDONLY);

		CHECK(file);
		REQUIRE(read(file, &value, 1) == 1);
		close(file);
		if (value == 'N')
			return;
		usleep(100000);
	}
	fail("mount hook not detached");
}

static void unload(void)
{
	CHECK(syscall(SYS_delete_module, "ksuota2", O_NONBLOCK));
	unchanged();
	for (unsigned int index = 0; index < 2; index++)
		REQUIRE(access(backups[index], F_OK) < 0 && errno == ENOENT);
	puts("TEST unload restored original inode, devt, mode, ownership and SELinux label");
}

static void verify_io(unsigned int block_size)
{
	struct stat info;
	unsigned long long size;
	int logical, physical, minimum, optimal;
	char link[128] = {0};
	char expected[4096], actual[4096], zero[4096] = {0};
	void *aligned;
	int front, backing, original;
	unsigned long long range[2] = {65536, 65536};

	for (unsigned int index = 0; index < 2; index++) {
		CHECK(stat(nodes[index], &info));
		REQUIRE(S_ISBLK(info.st_mode) && info.st_rdev != originals[index].st_rdev);
		REQUIRE((info.st_mode & 07777) == 0600 && info.st_uid == 0 && info.st_gid == 1000);
		CHECK(stat(backups[index], &info));
		REQUIRE(info.st_rdev == originals[index].st_rdev && info.st_ino == originals[index].st_ino);
		check_label(nodes[index], labels[index]);
		check_label(backups[index], labels[index]);
	}
	verify_ota_access();
	CHECK(readlink("/dev/block/by-name/init_boot_a", link, sizeof(link) - 1));
	REQUIRE(!strcmp(link, "../loop0p1"));
	front = open("/dev/block/by-name/init_boot_a", O_RDWR);
	CHECK(front);
	CHECK(ioctl(front, BLKGETSIZE64, &size));
	CHECK(ioctl(front, BLKSSZGET, &logical));
	CHECK(ioctl(front, BLKPBSZGET, &physical));
	CHECK(ioctl(front, BLKIOMIN, &minimum));
	CHECK(ioctl(front, BLKIOOPT, &optimal));
	REQUIRE(size == IMAGE_SIZE && logical == (int)block_size && physical == (int)block_size);
	original = open(backups[0], O_RDONLY);
	CHECK(original);
	int original_minimum, original_optimal;
	CHECK(ioctl(original, BLKIOMIN, &original_minimum));
	CHECK(ioctl(original, BLKIOOPT, &original_optimal));
	REQUIRE(minimum == original_minimum && optimal == original_optimal);
	printf("TEST geometry size=%llu logical=%d physical=%d minimum=%d optimal=%d\n",
	       size, logical, physical, minimum, optimal);
	REQUIRE(syscall(SYS_delete_module, "ksuota2", O_NONBLOCK) < 0 && errno == EWOULDBLOCK);
	puts("TEST open frontend prevents unload");
	backing = open(images[0], O_RDONLY);
	CHECK(backing);
	REQUIRE(pread(backing, actual, sizeof(actual), 0) == sizeof(actual));
	memset(expected, 0x7c, sizeof(expected));
	REQUIRE(pwrite(front, expected, sizeof(expected), 0) == sizeof(expected));
	REQUIRE(pread(backing, actual, sizeof(actual), 0) == sizeof(actual));
	REQUIRE(!memcmp(actual, expected, sizeof(actual)));
	puts("TEST buffered write visible in pre-cached shadow without caller fsync");
	CHECK(ioctl(front, BLKFLSBUF, 0));
	REQUIRE(pread(front, actual, sizeof(actual), 0) == sizeof(actual));
	REQUIRE(!memcmp(actual, expected, sizeof(actual)));
	REQUIRE(ioctl(front, BLKDISCARD, range) < 0 && errno == EOPNOTSUPP);
	CHECK(ioctl(front, BLKZEROOUT, range));
	CHECK(fsync(front));
	REQUIRE(pread(backing, actual, sizeof(actual), range[0]) == sizeof(actual));
	REQUIRE(!memcmp(actual, zero, sizeof(actual)));
	CHECK(fstat(backing, &info));
	REQUIRE(info.st_blocks * 512 >= IMAGE_SIZE && lseek(backing, 0, SEEK_HOLE) == IMAGE_SIZE);
	close(backing);
	close(front);
	front = open(nodes[0], O_RDWR | O_DIRECT);
	CHECK(front);
	REQUIRE(!posix_memalign(&aligned, 4096, 4096));
	memset(aligned, 0x5e, 4096);
	REQUIRE(pwrite(front, aligned, 4096, 4096) == 4096);
	backing = open(images[0], O_RDONLY | O_DIRECT);
	CHECK(backing);
	memset(aligned, 0, 4096);
	REQUIRE(pread(backing, aligned, 4096, 4096) == 4096);
	memset(expected, 0x5e, sizeof(expected));
	REQUIRE(!memcmp(aligned, expected, sizeof(expected)));
	if (block_size == 512) {
		memset(aligned, 0x3d, 512);
		REQUIRE(pwrite(front, aligned, 512, 512) == 512);
		REQUIRE(pread(backing, aligned, 4096, 0) == 4096);
		memset(expected, 0x7c, sizeof(expected));
		memset(expected + 512, 0x3d, 512);
		REQUIRE(!memcmp(aligned, expected, sizeof(expected)));
		puts("TEST 512-byte direct frontend write reaches shadow without altering adjacent sectors");
	}
	close(backing);
	puts("TEST direct write visible through direct shadow read without caller fsync");
	memset(aligned, 0, 4096);
	REQUIRE(pread(front, aligned, 4096, 4096) == 4096);
	memset(expected, 0x5e, sizeof(expected));
	REQUIRE(!memcmp(aligned, expected, sizeof(expected)));
	free(aligned);
	close(front);
	for (off_t offset = 0; offset < IMAGE_SIZE; offset += sizeof(actual)) {
		REQUIRE(pread(original, actual, sizeof(actual), offset) == sizeof(actual));
		REQUIRE(!memcmp(actual, zero, sizeof(actual)));
	}
	close(original);
	front = open(nodes[1], O_RDWR);
	CHECK(front);
	memset(expected, 0x6b, sizeof(expected));
	REQUIRE(pwrite(front, expected, sizeof(expected), 0) == sizeof(expected));
	backing = open(images[1], O_RDONLY);
	CHECK(backing);
	REQUIRE(pread(backing, actual, sizeof(actual), 0) == sizeof(actual));
	REQUIRE(!memcmp(actual, expected, sizeof(actual)));
	close(backing);
	close(front);
	for (unsigned int index = 2; index < 4; index++) {
		char path[64];
		struct loop_info64 loop_info = {0};
		int loop;

		snprintf(path, sizeof(path), "/dev/block/loop%u", index);
		loop = open(path, O_RDONLY);
		CHECK(loop);
		CHECK(ioctl(loop, LOOP_GET_STATUS64, &loop_info));
		REQUIRE(!!(loop_info.lo_flags & LO_FLAGS_DIRECT_IO) == read_number("/direct_io"));
		close(loop);
	}
	printf("TEST both loop backends direct_io=%d\n", read_number("/direct_io"));
	puts("TEST buffered/direct IO reaches shadow; real partition unchanged; discard denied; no holes");
}

int main(void)
{
	char scenario[32] = {0};
	char filesystem[16] = {0};
	struct stat info;
	int file, disk_loop, fs_loop;
	int remount_test, success_test, fallback_test, no_mount_test;
	unsigned int block_size;

	setbuf(stdout, NULL);
	file = open("/scenario", O_RDONLY);
	CHECK(file);
	CHECK(read(file, scenario, sizeof(scenario) - 1));
	close(file);
	remount_test = !strcmp(scenario, "remount");
	fallback_test = !strcmp(scenario, "fallback");
	no_mount_test = !strcmp(scenario, "no-mount");
	success_test = !strcmp(scenario, "pass") || remount_test || fallback_test;
	file = open("/filesystem", O_RDONLY);
	CHECK(file);
	CHECK(read(file, filesystem, sizeof(filesystem) - 1));
	close(file);
	block_size = read_number("/blocksize");
	printf("TEST early boot scenario=%s blocksize=%u filesystem=%s\n", scenario, block_size, filesystem);
	if (!access("/dev/console", F_OK))
		CHECK(unlink("/dev/console"));
	if (!access("/dev", F_OK))
		CHECK(rmdir("/dev"));
	REQUIRE(stat("/dev", &info) < 0 && errno == ENOENT);
	if (!remount_test) {
		load_module();
		CHECK(unlink("/dev/kmsg"));
		CHECK(rmdir("/dev"));
		puts("TEST custom init loaded module before storage or SELinux policy");
	}
	CHECK(mkdir("/dev", 0755));
	CHECK(mount("tmpfs", "/dev", "tmpfs", 0, NULL));
	CHECK(mount("proc", "/proc", "proc", 0, NULL));
	CHECK(mount("sysfs", "/sys", "sysfs", 0, NULL));
	load_policy();
	CHECK(mkdir("/dev/block", 0755));
	CHECK(mkdir("/dev/block/by-name", 0755));
	CHECK(mknod("/dev/loop-control", S_IFCHR | 0600, makedev(10, 237)));
	make_node("loop0", "/dev/block/loop0");
	make_node("loop1", "/dev/block/loop1");
	check_label("/dev/block/loop0", "u:object_r:kernel:s0");
	disk_loop = attach_loop("/dev/block/loop0", "/disk.img", block_size, LO_FLAGS_PARTSCAN);
	make_node("loop0p1", nodes[0]);
	make_node("loop0p2", nodes[1]);
	for (unsigned int index = 0; index < 2; index++) {
		CHECK(chown(nodes[index], 0, 1000));
		CHECK(chmod(nodes[index], 0660));
		CHECK(setxattr(nodes[index], "security.selinux", labels[index], strlen(labels[index]) + 1, 0));
		CHECK(stat(nodes[index], &originals[index]));
	}
	if (!strcmp(scenario, "unload-idle")) {
		sleep(1);
		REQUIRE(read_number("/sys/module/ksuota2/parameters/stage1_state") == 0);
		unload();
		CHECK(ioctl(disk_loop, LOOP_CLR_FD, 0));
		close(disk_loop);
		puts("TEST PASS unload with live fsnotify and mount triggers");
		reboot(RB_POWER_OFF);
		return 0;
	}
	errno = 0;
	REQUIRE(rename(nodes[0], "/dev/block/forbidden-rename") == -1 && errno == EACCES);
	puts("TEST kernel-domain rename denied before module activation");
	make_node("loop2", "/dev/block/loop2");
	make_node("loop3", "/dev/block/loop3");
	if (fallback_test) {
		/* Replace the watched directory without a /dev mount event. */
		sleep(2);
		CHECK(mount("tmpfs", "/dev/block/by-name", "tmpfs", 0, NULL));
	}
	if (!strcmp(scenario, "collision")) {
		file = open(backups[1], O_CREAT | O_EXCL | O_WRONLY, 0600);
		CHECK(file);
		close(file);
	}
	CHECK(symlink("../loop0p1", "/dev/block/by-name/init_boot_a"));
	/* A single partition event must not enter the one-shot stage too early. */
	if (!remount_test && !fallback_test) {
		sleep(1);
		REQUIRE(read_number("/sys/module/ksuota2/parameters/stage1_state") == 0);
		unchanged();
	}
	CHECK(symlink("../loop0p2", "/dev/block/by-name/init_boot_b"));
	if (!remount_test && !fallback_test && strcmp(scenario, "collision")) {
		wait_stage("stage1_state", 2);
		hidden_nodes();
		REQUIRE(module_state() == 1);
		puts("TEST fsnotify stage1 hides originals before shadow mount");
	} else if (fallback_test) {
		sleep(1);
		REQUIRE(read_number("/sys/module/ksuota2/parameters/stage1_state") == 0);
		unchanged();
		puts("TEST missed fsnotify fixture leaves stage1 unexecuted");
	}
	if (no_mount_test) {
		unload();
		CHECK(ioctl(disk_loop, LOOP_CLR_FD, 0));
		close(disk_loop);
		puts("TEST PASS protection without shadow mount");
		reboot(RB_POWER_OFF);
		return 0;
	}
	if (!strcmp(scenario, "rollback")) {
		file = open(nodes[1], O_CREAT | O_EXCL | O_WRONLY, 0600);
		CHECK(file);
		close(file);
	}
	fs_loop = attach_loop("/dev/block/loop1", "/qmcs.img", 4096, 0);
	CHECK(mount("/dev/block/loop1", "/mnt/vendor/qmcs", filesystem, 0,
		    !strcmp(filesystem, "vfat") ? "fmask=0000,dmask=0000" : NULL));
	if (remount_test) {
		load_module();
		wait_stage("stage1_state", 2);
		hidden_nodes();
		CHECK(mount("/dev/block/loop1", "/mnt/vendor/qmcs", filesystem, MS_REMOUNT,
			    !strcmp(filesystem, "vfat") ? "fmask=0000,dmask=0000" : NULL));
		sleep(1);
		REQUIRE(read_number("/sys/module/ksuota2/parameters/stage2_state") == 0);
		hidden_nodes();
		puts("TEST MS_REMOUNT does not trigger stage2; stage1 protection remains");
		CHECK(umount("/mnt/vendor/qmcs"));
		CHECK(mount("/dev/block/loop1", "/mnt/vendor/qmcs", filesystem, 0,
			    !strcmp(filesystem, "vfat") ? "fmask=0000,dmask=0000" : NULL));
	}
	for (unsigned int attempt = 0; attempt < 100; attempt++) {
		int state = module_state();

		if (read_number("/sys/module/ksuota2/parameters/stage2_state") >= 2 &&
		    (state < 0 || state == 2))
			break;
		usleep(100000);
	}
	hook_detached();
	if (success_test) {
		REQUIRE(module_state() == 2);
		REQUIRE(read_number("/sys/module/ksuota2/parameters/stage1_state") == 2);
		verify_io(block_size);
	} else {
		int expected = (!strcmp(scenario, "collision") || !strcmp(scenario, "rollback")) ? -EEXIST :
			(!strcmp(scenario, "missing") ? -ENOENT : -EINVAL);

		REQUIRE(module_state() == expected);
		if (!strcmp(scenario, "collision")) {
			CHECK(stat(backups[0], &info));
			REQUIRE(info.st_ino == originals[0].st_ino);
			CHECK(stat(nodes[1], &info));
			REQUIRE(info.st_ino == originals[1].st_ino);
			CHECK(unlink(backups[1]));
		} else {
			if (!strcmp(scenario, "rollback")) {
				CHECK(stat(nodes[1], &info));
				REQUIRE(S_ISREG(info.st_mode));
				CHECK(unlink(nodes[1]));
			}
			hidden_nodes();
		}
		if (!strcmp(scenario, "wrong-size")) {
			CHECK(stat(images[1], &info));
			REQUIRE(info.st_size == 17);
		}
		if (!strcmp(scenario, "sparse")) {
			CHECK(stat(images[1], &info));
			REQUIRE(info.st_size == IMAGE_SIZE && info.st_blocks * 512 < IMAGE_SIZE);
		}
		puts("TEST stage failure does not restore hidden original nodes");
	}
	/* Repeated filesystem activity and a second matching mount cannot rerun stages. */
	{
		int state = module_state();
		struct stat before[2], after;

		for (unsigned int index = 0; index < 2; index++)
			CHECK(stat(!strcmp(scenario, "collision") && index == 1 ? nodes[index] : backups[index], &before[index]));
		CHECK(umount2("/mnt/vendor/qmcs", MNT_DETACH));
		CHECK(mount("/dev/block/loop1", "/mnt/vendor/qmcs", filesystem, 0,
			    !strcmp(filesystem, "vfat") ? "fmask=0000,dmask=0000" : NULL));
		for (unsigned int index = 0; index < 32; index++) {
			CHECK(symlink("../absent", "/dev/block/by-name/unrelated"));
			CHECK(unlink("/dev/block/by-name/unrelated"));
		}
		sleep(1);
		REQUIRE(module_state() == state);
		for (unsigned int index = 0; index < 2; index++) {
			CHECK(stat(!strcmp(scenario, "collision") && index == 1 ? nodes[index] : backups[index], &after));
			REQUIRE(before[index].st_ino == after.st_ino && before[index].st_rdev == after.st_rdev);
		}
		puts("TEST repeated events do not rerun either stage");
	}
	unload();
	if (success_test) {
		char data[4096], expected[4096];

		file = open(images[1], O_RDONLY);
		CHECK(file);
		memset(expected, 0x6b, sizeof(expected));
		REQUIRE(pread(file, data, sizeof(data), 0) == sizeof(data));
		REQUIRE(!memcmp(data, expected, sizeof(data)));
		close(file);
		file = open(nodes[1], O_RDONLY);
		CHECK(file);
		memset(expected, 0, sizeof(expected));
		for (off_t offset = 0; offset < IMAGE_SIZE; offset += sizeof(data)) {
			REQUIRE(pread(file, data, sizeof(data), offset) == sizeof(data));
			REQUIRE(!memcmp(data, expected, sizeof(data)));
		}
		close(file);
		puts("TEST close/unload flushes buffered data; second real partition unchanged");
	}
	CHECK(umount("/mnt/vendor/qmcs"));
	CHECK(ioctl(fs_loop, LOOP_CLR_FD, 0));
	CHECK(ioctl(disk_loop, LOOP_CLR_FD, 0));
	close(fs_loop);
	close(disk_loop);
	puts("TEST PASS");
	reboot(RB_POWER_OFF);
	return 0;
}
