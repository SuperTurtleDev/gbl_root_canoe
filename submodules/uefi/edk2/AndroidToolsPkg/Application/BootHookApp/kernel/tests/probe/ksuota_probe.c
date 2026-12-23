#include <linux/blkdev.h>
#include <linux/cred.h>
#include <linux/fs.h>
#include <linux/fs_struct.h>
#include <linux/module.h>
#include <linux/mount.h>
#include <linux/namei.h>
#include <linux/pid_namespace.h>
#include <linux/sched/task.h>
#include <linux/workqueue.h>

struct probe_target {
	const char *name;
	umode_t type;
	bool check_write_open;
};

static const struct probe_target targets[] = {
	{ "/mnt", S_IFDIR, false },
	{ "/mnt/vendor", S_IFDIR, false },
	{ "/mnt/vendor/qmcs", S_IFDIR, false },
	{ "/dev/block", S_IFDIR, false },
	{ "/dev/block/by-name", S_IFDIR, false },
	{ "/dev/block/by-name/abl_a", S_IFBLK, false },
	{ "/dev/block/by-name/abl_b", S_IFBLK, false },
	{ "/mnt/vendor/qmcs/abl_a.img", S_IFREG, true },
	{ "/mnt/vendor/qmcs/abl_b.img", S_IFREG, true },
	{ "/dev/loop-control", S_IFCHR, true },
	{ "/dev/block/loop0", S_IFBLK, false },
	{ "/dev/block/loop1", S_IFBLK, false },
};

static const char *const profile_names[] = { "caller", "pid1", "kthreadd" };
static const struct cred *profiles[ARRAY_SIZE(profile_names)];
static int done;
static const struct kernel_param_ops done_ops = { .get = param_get_int };
module_param_cb(done, &done_ops, &done, 0444);

static const struct cred *task_credentials(pid_t number)
{
	struct task_struct *task;
	const struct cred *credentials = NULL;

	rcu_read_lock();
	task = pid_task(find_pid_ns(number, &init_pid_ns), PIDTYPE_PID);
	if (task)
		credentials = get_task_cred(task);
	rcu_read_unlock();
	return credentials;
}

static int initial_root(struct path *root)
{
	struct task_struct *task;
	int result = -ESRCH;

	rcu_read_lock();
	task = pid_task(find_pid_ns(1, &init_pid_ns), PIDTYPE_PID);
	if (task) {
		task_lock(task);
		if (task->fs) {
			get_fs_root(task->fs, root);
			result = 0;
		}
		task_unlock(task);
	}
	rcu_read_unlock();
	return result;
}

static void test_open(const char *profile, const struct probe_target *target,
		      const struct path *path, int access)
{
	struct file *file;
	int flags = access | O_LARGEFILE | O_NONBLOCK;

	if (target->type == S_IFDIR)
		flags |= O_DIRECTORY;
	file = dentry_open(path, flags, current_cred());
	pr_info("ksuota_probe: profile=%s path=%s open=%s result=%ld\n", profile,
		target->name, access == O_RDWR ? "RDWR-no-IO" : "RDONLY-no-IO",
		IS_ERR(file) ? PTR_ERR(file) : 0L);
	if (!IS_ERR(file)) {
		if (target->type == S_IFBLK)
			pr_info("ksuota_probe: profile=%s path=%s capacity=%llu logical=%u\n",
				profile, target->name, bdev_nr_bytes(file_bdev(file)),
				bdev_logical_block_size(file_bdev(file)));
		fput(file);
	}
}

static void test_target(const char *profile, const struct path *root,
			const struct probe_target *target)
{
	struct path path;
	struct inode *inode;
	struct kstat metadata;
	int result;

	result = vfs_path_lookup(root->dentry, root->mnt, target->name,
				target->type == S_IFBLK ? LOOKUP_FOLLOW : 0, &path);
	pr_info("ksuota_probe: profile=%s path=%s lookup=%d\n", profile, target->name, result);
	if (result)
		return;
	inode = d_inode(path.dentry);
	pr_info("ksuota_probe: profile=%s path=%s mode=%o dev=%u:%u mount_root=%d\n",
		profile, target->name, inode->i_mode, MAJOR(inode->i_rdev),
		MINOR(inode->i_rdev), path.dentry == path.mnt->mnt_root);
	if ((inode->i_mode & S_IFMT) != target->type) {
		path_put(&path);
		return;
	}
	result = generic_permission(mnt_idmap(path.mnt), inode,
				    target->type == S_IFDIR ? MAY_EXEC : MAY_READ | MAY_WRITE);
	pr_info("ksuota_probe: profile=%s path=%s generic_permission=%d\n",
		profile, target->name, result);
	result = vfs_getattr(&path, &metadata, STATX_SIZE | STATX_BLOCKS, 0);
	pr_info("ksuota_probe: profile=%s path=%s getattr=%d\n", profile, target->name, result);
	test_open(profile, target, &path, O_RDONLY);
	if (target->check_write_open)
		test_open(profile, target, &path, O_RDWR);
	path_put(&path);
}

static void run_probe(struct work_struct *work)
{
	struct path root;
	const struct cred *saved;
	unsigned int profile, target;
	int result = initial_root(&root);

	if (result) {
		pr_err("ksuota_probe: initial_root=%d\n", result);
		WRITE_ONCE(done, result);
		return;
	}
	for (profile = 0; profile < ARRAY_SIZE(profiles); profile++) {
		if (!profiles[profile])
			continue;
		saved = override_creds(profiles[profile]);
		pr_info("ksuota_probe: BEGIN profile=%s uid=%u fsuid=%u\n",
			profile_names[profile], __kuid_val(current_uid()),
			__kuid_val(current_fsuid()));
		for (target = 0; target < ARRAY_SIZE(targets); target++)
			test_target(profile_names[profile], &root, &targets[target]);
		revert_creds(saved);
	}
	path_put(&root);
	pr_info("ksuota_probe: DONE; no writes, ioctls, node changes or loop bindings\n");
	WRITE_ONCE(done, 1);
}

static DECLARE_WORK(probe_work, run_probe);

static int __init probe_init(void)
{
	profiles[0] = get_current_cred();
	profiles[1] = task_credentials(1);
	profiles[2] = task_credentials(2);
	schedule_work(&probe_work);
	return 0;
}

static void __exit probe_exit(void)
{
	unsigned int profile;

	cancel_work_sync(&probe_work);
	for (profile = 0; profile < ARRAY_SIZE(profiles); profile++)
		if (profiles[profile])
			put_cred(profiles[profile]);
	pr_info("ksuota_probe: unloaded\n");
}

module_init(probe_init);
module_exit(probe_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("One-shot non-writing VFS permission diagnostics");
MODULE_IMPORT_NS(VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver);
