#include <linux/bio.h>
#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/ctype.h>
#include <linux/fdtable.h>
#include <linux/fs.h>
#include <linux/fs_struct.h>
#include <linux/fsnotify_backend.h>
#include <linux/loop.h>
#include <linux/major.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mount.h>
#include <linux/mutex.h>
#include <linux/namei.h>
#include <linux/pid_namespace.h>
#include <linux/sched/task.h>
#include <linux/slab.h>
#include <linux/workqueue.h>
#include <linux/xattr.h>
#include <trace/hooks/blk.h>
#include "otahook_policy.h"

#define MAX_PROTECTED 16
#define PART_LEN 37
#define DEV_DIR "/dev/block"

struct protected_part {
	char part[PART_LEN];
	char node[DISK_NAME_LEN];
	char backup[DISK_NAME_LEN + 6];
	char front[DISK_NAME_LEN];
	struct dentry *original;
	struct dentry *replacement;
	struct file *loop;
	struct gendisk *disk;
	struct queue_limits geometry;
	loff_t capacity;
	bool registered;
	bool hidden;
	int geometry_error;
	bool armed;
};

static char *protect = "abl_a,abl_b";
static char *shadow_dir = "/mnt/vendor/qmcs";
static bool direct_io = true;
static int state;
static bool hook_active;
static bool fsnotify_active;
/* 0 not run, 1 running, 2 succeeded, 3 failed. Protected by stage_lock. */
static int stage1_state, stage2_state;
static int stage1_result, stage2_result;
static const struct kernel_param_ops state_ops = {
	.get = param_get_int,
};
static const struct kernel_param_ops hook_ops = {
	.get = param_get_bool,
};
module_param(protect, charp, 0444);
module_param(shadow_dir, charp, 0444);
module_param(direct_io, bool, 0444);
module_param_cb(state, &state_ops, &state, 0444);
module_param_cb(stage1_state, &state_ops, &stage1_state, 0444);
module_param_cb(stage2_state, &state_ops, &stage2_state, 0444);
module_param_cb(fsnotify_active, &hook_ops, &fsnotify_active, 0444);
module_param_cb(hook_active, &hook_ops, &hook_active, 0444);
MODULE_PARM_DESC(protect, "Comma-separated GPT PARTNAME list");
MODULE_PARM_DESC(shadow_dir, "Mount point containing existing PARTNAME.img files");
MODULE_PARM_DESC(direct_io, "Require loop direct I/O (default on; synchronous writes remain enabled)");
MODULE_PARM_DESC(state, "0 waiting for protection, 1 protected/preparing, 2 redirected, negative errno on failure");

static struct protected_part parts[MAX_PROTECTED];
static unsigned int part_count;
static struct path devdir;
static struct path shadow_root;
static struct bio_set clone_pool;
static const struct cred *operation_cred;
static DEFINE_MUTEX(stage_lock);
static struct path *pending_shadow;
static struct fsnotify_group *node_group;
static struct fsnotify_mark *node_marks[4];
static struct inode *watched_inodes[4];
static const char *activation_stage = "mount";
static const char *activation_part = "-";
static int block_major;
static bool stopping;
static void activate_work(struct work_struct *work);
static DECLARE_WORK(activation, activate_work);

static int initial_root(struct path *root)
{
	struct task_struct *init;
	int result = -ESRCH;

	rcu_read_lock();
	init = pid_task(find_pid_ns(1, &init_pid_ns), PIDTYPE_PID);
	if (init) {
		task_lock(init);
		if (init->fs) {
			get_fs_root(init->fs, root);
			result = 0;
		}
		task_unlock(init);
	}
	rcu_read_unlock();
	return result;
}

static int lookup_root(const struct path *root, const char *name,
					   unsigned int flags, struct path *path)
{
	return vfs_path_lookup(root->dentry, root->mnt, name, flags, path);
}

static long file_ioctl(struct file *file, unsigned int command, unsigned long arg)
{
	if (!file->f_op->unlocked_ioctl)
		return -ENOTTY;
	return file->f_op->unlocked_ioctl(file, command, arg);
}

static int resolve_part(struct protected_part *part, const struct path *root)
{
	char name[sizeof(DEV_DIR "/by-name/") + PART_LEN];
	struct block_device *bdev;
	const struct queue_limits *limits;
	struct file *original;
	struct path path;
	unsigned int index;
	int result;

	snprintf(name, sizeof(name), DEV_DIR "/by-name/%s", part->part);
	result = lookup_root(root, name, LOOKUP_FOLLOW, &path);
	if (result)
		return result;
	result = -ENODEV;
	if (path.mnt != devdir.mnt || !S_ISBLK(d_inode(path.dentry)->i_mode) ||
		path.dentry->d_parent != devdir.dentry ||
		!uid_eq(d_inode(path.dentry)->i_uid, GLOBAL_ROOT_UID))
		goto out;
	original = dentry_open(&path, O_RDONLY | O_NONBLOCK | O_LARGEFILE, current_cred());
	if (IS_ERR(original)) {
		result = PTR_ERR(original);
		goto out;
	}
	bdev = file_bdev(original);
	if (!bdev->bd_meta_info || strcmp(bdev->bd_meta_info->volname, part->part))
		goto close;
	part->capacity = bdev_nr_bytes(bdev);
	part->geometry.logical_block_size = bdev_logical_block_size(bdev);
	part->geometry.physical_block_size = bdev_physical_block_size(bdev);
	part->geometry.io_min = bdev_io_min(bdev);
	part->geometry.io_opt = bdev_io_opt(bdev);
	limits = &bdev_get_queue(bdev)->limits;
	part->geometry_error = 0;
	if (part->capacity <= 0 || limits->alignment_offset ||
		(limits->flags & BLK_FLAG_MISALIGNED) ||
		bdev->bd_start_sect % (max(limits->physical_block_size, limits->io_min) >> SECTOR_SHIFT) ||
		part->geometry.logical_block_size > PAGE_SIZE)
		part->geometry_error = -EOPNOTSUPP;
	for (index = 0; index < part_count; index++) {
		if (parts[index].original == path.dentry) {
			result = -EEXIST;
			goto close;
		}
	}
	spin_lock(&path.dentry->d_lock);
	result = strscpy(part->node, path.dentry->d_name.name, sizeof(part->node));
	spin_unlock(&path.dentry->d_lock);
	if (result < 0)
		goto close;
	snprintf(part->backup, sizeof(part->backup), ".%s.bak", part->node);
	part->original = dget(path.dentry);
	result = 0;
	close:
	fput(original);
	out:
	path_put(&path);
	return result;
}

static struct file *open_shadow(struct protected_part *part)
{
	char name[PART_LEN + sizeof(".img")];
	struct file *image;
	struct path path;
	struct kstat metadata;
	int result;

	snprintf(name, sizeof(name), "%s.img", part->part);
	result = lookup_root(&shadow_root, name, 0, &path);
	if (result)
		return ERR_PTR(result);
	result = -EINVAL;
	if (!d_is_reg(path.dentry) || d_inode(path.dentry)->i_nlink != 1)
		goto fail;
	result = generic_permission(mnt_idmap(path.mnt), d_inode(path.dentry),
								MAY_READ | MAY_WRITE);
	if (result)
		goto fail;
	image = dentry_open(&path, O_RDWR | O_LARGEFILE, current_cred());
	if (IS_ERR(image)) {
		path_put(&path);
		return image;
	}
	if (image->f_cred != operation_cred) {
		path_put(&path);
		fput(image);
		return ERR_PTR(-EACCES);
	}
	if (!image->f_op->fsync) {
		result = -EOPNOTSUPP;
		path_put(&path);
		fput(image);
		return ERR_PTR(result);
	}
	result = vfs_getattr(&path, &metadata, STATX_SIZE | STATX_BLOCKS, 0);
	if (!result && (metadata.size != part->capacity ||
		metadata.blocks < DIV_ROUND_UP_ULL(part->capacity, 512)))
		result = -EINVAL;
	if (!result && vfs_llseek(image, 0, SEEK_HOLE) != part->capacity)
		result = -EINVAL;
	path_put(&path);
	if (!result)
		return image;
	fput(image);
	return ERR_PTR(result);
	fail:
	path_put(&path);
	return ERR_PTR(result);
}

static int bind_loop(struct protected_part *part, const struct path *root)
{
	char name[sizeof(DEV_DIR "/loop") + 24];
	struct file *control, *image, *loop;
	struct queue_limits limits;
	struct request_queue *queue;
	struct path path;
	dev_t loop_dev;
	long index;
	int descriptor, result;

	activation_stage = "open-shadow";
	image = open_shadow(part);
	if (IS_ERR(image))
		return PTR_ERR(image);
	activation_stage = "loop-control";
	result = lookup_root(root, "/dev/loop-control", 0, &path);
	if (result)
		goto close_image;
	if (!S_ISCHR(d_inode(path.dentry)->i_mode) ||
		d_inode(path.dentry)->i_rdev != MKDEV(MISC_MAJOR, LOOP_CTRL_MINOR)) {
		path_put(&path);
	result = -ENODEV;
	goto close_image;
		}
		control = dentry_open(&path, O_RDWR, current_cred());
		path_put(&path);
		if (IS_ERR(control)) {
			result = PTR_ERR(control);
			goto close_image;
		}
		index = file_ioctl(control, LOOP_CTL_GET_FREE, 0);
		fput(control);
		if (index < 0) {
			result = index;
			goto close_image;
		}
		activation_stage = "loop-node";
		snprintf(name, sizeof(name), DEV_DIR "/loop%ld", index);
		result = lookup_root(root, name, 0, &path);
		if (result)
			goto close_image;
		loop_dev = d_inode(path.dentry)->i_rdev;
		result = S_ISBLK(d_inode(path.dentry)->i_mode) &&
			MAJOR(loop_dev) == LOOP_MAJOR ? 0 : -ENODEV;
		path_put(&path);
		if (result)
			goto close_image;
		loop = bdev_file_open_by_dev(loop_dev,
									 BLK_OPEN_READ | BLK_OPEN_WRITE, NULL, NULL);
		if (IS_ERR(loop)) {
			result = PTR_ERR(loop);
			goto close_image;
		}
		if (bdev_is_partition(file_bdev(loop)) ||
		    strcmp(file_bdev(loop)->bd_disk->disk_name, strrchr(name, '/') + 1)) {
			result = -ESTALE;
			goto close_loop;
		}
		activation_stage = "loop-bind";
		descriptor = get_unused_fd_flags(O_CLOEXEC);
		if (descriptor < 0) {
			result = descriptor;
			goto close_loop;
		}
		fd_install(descriptor, get_file(image));
		result = file_ioctl(loop, LOOP_SET_FD, descriptor);
		close_fd(descriptor);
		if (result)
			goto close_loop;
	activation_stage = "loop-geometry";
	result = file_ioctl(loop, LOOP_SET_BLOCK_SIZE, part->geometry.logical_block_size);
	if (result)
		goto detach_loop;
	activation_stage = "loop-direct-io";
	result = file_ioctl(loop, LOOP_SET_DIRECT_IO, direct_io);
	if (result)
		goto detach_loop;
	queue = bdev_get_queue(file_bdev(loop));
	blk_mq_freeze_queue(queue);
	limits = queue_limits_start_update(queue);
	limits.max_hw_discard_sectors = 0;
	limits.max_write_zeroes_sectors = 0;
	result = queue_limits_commit_update(queue, &limits);
	blk_mq_unfreeze_queue(queue);
	if (!result && bdev_nr_bytes(file_bdev(loop)) != part->capacity)
		result = -EINVAL;
	if (result)
		goto detach_loop;
	part->loop = loop;
	pr_info("ksuota2: %s: loop%ld dev=%u:%u direct-io=%u write-through=1\n",
		part->part, index, MAJOR(loop_dev), MINOR(loop_dev), direct_io);
	goto close_image;
	detach_loop:
	file_ioctl(loop, LOOP_CLR_FD, 0);
	close_loop:
	bdev_fput(loop);
	close_image:
	fput(image);
	return result;
}

static void complete_clone(struct bio *clone)
{
	struct bio *original = clone->bi_private;

	original->bi_status = clone->bi_status;
	bio_put(clone);
	bio_endio(original);
}

static void submit_front(struct bio *bio)
{
	struct protected_part *part = bio->bi_bdev->bd_disk->private_data;
	struct bio *clone;

	if (bio_op(bio) != REQ_OP_READ && bio_op(bio) != REQ_OP_WRITE &&
		bio_op(bio) != REQ_OP_FLUSH) {
		bio->bi_status = BLK_STS_NOTSUPP;
	bio_endio(bio);
	return;
		}
		clone = bio_alloc_clone(file_bdev(part->loop), bio, GFP_NOIO, &clone_pool);
		if (!clone) {
			bio_io_error(bio);
			return;
		}
		clone->bi_private = bio;
		clone->bi_end_io = complete_clone;
		if (bio_op(clone) == REQ_OP_WRITE)
			clone->bi_opf |= REQ_SYNC | REQ_FUA;
		submit_bio(clone);
}

static const struct block_device_operations front_ops = {
	.owner = THIS_MODULE,
	.submit_bio = submit_front,
};

static int create_front(struct protected_part *part, unsigned int index)
{
	struct queue_limits limits = part->geometry;
	int result;

	limits.features = BLK_FEAT_WRITE_CACHE;
	limits.max_hw_sectors = 1024;
	part->disk = blk_alloc_disk(&limits, NUMA_NO_NODE);
	if (IS_ERR(part->disk)) {
		result = PTR_ERR(part->disk);
		part->disk = NULL;
		return result;
	}
	part->disk->major = block_major;
	part->disk->first_minor = index;
	part->disk->minors = 1;
	part->disk->flags |= GENHD_FL_NO_PART;
	part->disk->fops = &front_ops;
	part->disk->private_data = part;
	part->disk->part0->bd_mapping->host->i_flags |= S_SYNC;
	strscpy(part->disk->disk_name, part->front, DISK_NAME_LEN);
	set_capacity(part->disk, part->capacity >> SECTOR_SHIFT);
	result = add_disk(part->disk);
	if (!result) {
		part->registered = true;
	} else {
		put_disk(part->disk);
		part->disk = NULL;
	}
	return result;
}

static int check_child(const char *name, struct dentry *expected)
{
	struct qstr key = QSTR_INIT(name, strlen(name));
	struct dentry *found = d_hash_and_lookup(devdir.dentry, &key);
	int result;

	if (IS_ERR(found))
		return PTR_ERR(found);
	result = found == expected ? 0 : -ESTALE;
	dput(found);
	return result;
}

static int move_node(struct dentry *source, const char *old_name,
					 const char *new_name, struct dentry *exchange)
{
	struct inode *parent = d_inode(devdir.dentry);
	struct file *directory;
	struct dentry *destination;
	struct renamedata rename = {
		.old_mnt_idmap = mnt_idmap(devdir.mnt),
		.new_mnt_idmap = mnt_idmap(devdir.mnt),
		.old_dir = parent, .new_dir = parent,
		.old_dentry = source,
		.flags = exchange ? RENAME_EXCHANGE : RENAME_NOREPLACE,
	};
	int result;

	directory = dentry_open(&devdir, O_PATH | O_DIRECTORY, current_cred());
	if (IS_ERR(directory))
		return PTR_ERR(directory);
	result = mnt_want_write_file(directory);
	if (result)
		goto close;
	destination = lookup_one_len_unlocked(new_name, devdir.dentry, strlen(new_name));
	if (IS_ERR(destination)) {
		result = PTR_ERR(destination);
		goto drop_write;
	}
	inode_lock_nested(parent, I_MUTEX_PARENT);
	result = IS_DEADDIR(parent) ? -ENOENT : check_child(old_name, source);
	if (!result)
		result = check_child(new_name, destination);
	if (!result && (exchange ? destination != exchange : !d_is_negative(destination)))
		result = exchange ? -ESTALE : -EEXIST;
	if (!result) {
		rename.new_dentry = destination;
		result = vfs_rename(&rename);
	}
	inode_unlock(parent);
	dput(destination);
	drop_write:
	mnt_drop_write_file(directory);
	close:
	fput(directory);
	return result;
}

/* Use the VFS so SELinux updates its inode SID as well as the xattr. */
static int copy_selinux_label(struct dentry *source, struct dentry *target)
{
	struct mnt_idmap *idmap = mnt_idmap(devdir.mnt);
	char *context;
	ssize_t size, length;
	int result;

	size = vfs_getxattr(idmap, source, XATTR_NAME_SELINUX, NULL, 0);
	if (size < 0)
		return size;
	if (!size || size > XATTR_SIZE_MAX)
		return -EINVAL;
	context = kmalloc(size, GFP_KERNEL);
	if (!context)
		return -ENOMEM;
	length = vfs_getxattr(idmap, source, XATTR_NAME_SELINUX, context, size);
	if (length < 0)
		result = length;
	else
		result = vfs_setxattr(idmap, target, XATTR_NAME_SELINUX, context, length, 0);
	kfree(context);
	return result;
}

static int install_front(struct protected_part *part)
{
	struct inode *parent = d_inode(devdir.dentry);
	struct dentry *entry;
	struct file *directory;
	struct iattr attributes = {
		.ia_valid = ATTR_UID | ATTR_GID | ATTR_MODE,
		.ia_uid = d_inode(part->original)->i_uid,
		.ia_gid = d_inode(part->original)->i_gid,
		.ia_mode = S_IFBLK | 0600,
	};
	int result;

	directory = dentry_open(&devdir, O_PATH | O_DIRECTORY, current_cred());
	if (IS_ERR(directory))
		return PTR_ERR(directory);
	result = mnt_want_write_file(directory);
	if (result)
		goto close;
	entry = lookup_one_len_unlocked(part->node, devdir.dentry, strlen(part->node));
	if (IS_ERR(entry)) {
		result = PTR_ERR(entry);
		goto drop_write;
	}
	inode_lock_nested(parent, I_MUTEX_PARENT);
	result = check_child(part->node, entry);
	if (!result)
		result = d_is_negative(entry) ? 0 : -EEXIST;
	if (!result)
		result = vfs_mknod(mnt_idmap(devdir.mnt), parent, entry,
				   S_IFBLK | 0600, disk_devt(part->disk));
	inode_unlock(parent);
	if (result)
		goto put;
	part->replacement = dget(entry);
	part->armed = true;
	inode_lock(d_inode(entry));
	result = notify_change(mnt_idmap(devdir.mnt), entry, &attributes, NULL);
	inode_unlock(d_inode(entry));
	if (!result) {
		activation_stage = "selinux-label";
		result = copy_selinux_label(part->original, entry);
	}
put:
	dput(entry);
drop_write:
	mnt_drop_write_file(directory);
close:
	fput(directory);
	return result;
}

/* Remove only our replacement. Never restore originals on stage-two failure. */
static int remove_front(struct protected_part *part)
{
	struct inode *parent = d_inode(devdir.dentry);
	struct file *directory;
	int result;

	if (!part->armed)
		return 0;
	directory = dentry_open(&devdir, O_PATH | O_DIRECTORY, current_cred());
	if (IS_ERR(directory))
		return PTR_ERR(directory);
	result = mnt_want_write_file(directory);
	if (!result) {
		inode_lock_nested(parent, I_MUTEX_PARENT);
		result = check_child(part->node, part->replacement);
		if (!result)
			result = vfs_unlink(mnt_idmap(devdir.mnt), parent, part->replacement, NULL);
		inode_unlock(parent);
		mnt_drop_write_file(directory);
	}
	fput(directory);
	if (!result)
		part->armed = false;
	return result;
}

static void remove_fronts(void)
{
	unsigned int index = part_count;

	while (index--) {
		int result = remove_front(&parts[index]);

		if (result)
			pr_err("ksuota2: remove frontend %s failed=%d\n", parts[index].node, result);
	}
}

static void restore_all(void)
{
	unsigned int index = part_count;

	while (index--) {
		struct protected_part *part = &parts[index];
		int result = remove_front(part);

		if (!result && part->hidden) {
			result = move_node(part->original, part->backup, part->node, NULL);
			if (!result) {
				part->hidden = false;
				pr_info("ksuota2: restored %s\n", part->node);
			}
		}
		if (result)
			pr_crit("ksuota2: restore %s failed=%d; original at %s/%s\n",
				part->node, result, DEV_DIR, part->backup);
	}
}

static void release_all(void)
{
	unsigned int index;

	for (index = 0; index < part_count; index++) {
		struct protected_part *part = &parts[index];
		int result;

		if (part->registered)
			del_gendisk(part->disk);
		if (part->disk)
			put_disk(part->disk);
		if (part->loop) {
			result = sync_blockdev(file_bdev(part->loop));
			if (result)
				pr_err("ksuota2: loop sync %s failed=%d\n", part->part, result);
			result = file_ioctl(part->loop, LOOP_CLR_FD, 0);
			if (result)
				pr_err("ksuota2: loop detach %s failed=%d\n", part->part, result);
			bdev_fput(part->loop);
		}
		dput(part->replacement);
		dput(part->original);
	}
	if (devdir.dentry)
		path_put(&devdir);
	if (block_major > 0)
		unregister_blkdev(block_major, "ksuota2");
}

/* Callbacks never take stage_lock: unregister waits for callbacks under it. */
static int node_event(struct fsnotify_mark *mark, u32 mask, struct inode *inode,
		      struct inode *dir, const struct qstr *name, u32 cookie)
{
	if (!READ_ONCE(stopping) && READ_ONCE(fsnotify_active))
		schedule_work(&activation);
	return 0;
}

static void free_node_mark(struct fsnotify_mark *mark)
{
	kfree(mark);
}

static const struct fsnotify_ops node_ops = {
	.handle_inode_event = node_event,
	.free_mark = free_node_mark,
};

static void stop_node_trigger(void)
{
	unsigned int index;

	WRITE_ONCE(fsnotify_active, false);
	if (!node_group)
		return;
	for (index = 0; index < ARRAY_SIZE(node_marks); index++) {
		if (!node_marks[index])
			continue;
		fsnotify_destroy_mark(node_marks[index], node_group);
		fsnotify_put_mark(node_marks[index]);
		node_marks[index] = NULL;
		watched_inodes[index] = NULL;
	}
	fsnotify_put_group(node_group);
	node_group = NULL;
}

/* Walk existing ancestors once per event; no timer or resource retry loop. */
static int arm_node_trigger(const struct path *root)
{
	static const char * const names[] = {"/", "/dev", DEV_DIR, DEV_DIR "/by-name"};
	unsigned int index;
	int result;

	if (!node_group) {
		node_group = fsnotify_alloc_group(&node_ops, 0);
		if (IS_ERR(node_group)) {
			result = PTR_ERR(node_group);
			node_group = NULL;
			return result;
		}
		WRITE_ONCE(fsnotify_active, true);
	}
	for (index = 0; index < ARRAY_SIZE(names); index++) {
		struct fsnotify_mark *mark;
		struct path path;

		result = lookup_root(root, names[index], LOOKUP_DIRECTORY, &path);
		if (result == -ENOENT)
			break;
		if (result)
			return result;
		if (node_marks[index] && watched_inodes[index] == d_inode(path.dentry)) {
			path_put(&path);
			continue;
		}
		if (node_marks[index]) {
			fsnotify_destroy_mark(node_marks[index], node_group);
			fsnotify_put_mark(node_marks[index]);
			node_marks[index] = NULL;
			watched_inodes[index] = NULL;
		}
		mark = kzalloc(sizeof(*mark), GFP_KERNEL);
		if (!mark) {
			path_put(&path);
			return -ENOMEM;
		}
		fsnotify_init_mark(mark, node_group);
		mark->mask = FS_CREATE | FS_MOVED_TO | FS_ATTRIB | FS_EVENT_ON_CHILD;
		result = fsnotify_add_inode_mark(mark, d_inode(path.dentry), 0);
		if (!result) {
			node_marks[index] = mark;
			watched_inodes[index] = d_inode(path.dentry);
		} else {
			fsnotify_put_mark(mark);
		}
		path_put(&path);
		if (result)
			return result;
	}
	return 0;
}

static void mount_seen(void *unused, struct path *mountpoint, struct vfsmount *mnt)
{
	struct path *captured;
	char *buffer, *name;

	if (READ_ONCE(stopping))
		return;
	buffer = kmalloc(PATH_MAX, GFP_KERNEL);
	if (!buffer)
		return;
	name = d_path(mountpoint, buffer, PATH_MAX);
	if (IS_ERR(name))
		goto out;
	/* /dev may be mounted over an inode watched during early init. */
	if (!strcmp(name, "/dev") && !READ_ONCE(stage1_state))
		schedule_work(&activation);
	if (strcmp(name, shadow_dir) || READ_ONCE(stage2_state))
		goto out;
	captured = kmalloc(sizeof(*captured), GFP_KERNEL);
	if (!captured)
		goto out;
	captured->mnt = mnt;
	captured->dentry = mnt->mnt_root;
	path_get(captured);
	if (cmpxchg(&pending_shadow, NULL, captured)) {
		path_put(captured);
		kfree(captured);
	} else {
		schedule_work(&activation);
	}
out:
	kfree(buffer);
}

static void stop_mount_trigger(void)
{
	if (!hook_active)
		return;
	WRITE_ONCE(hook_active, false);
	unregister_trace_android_vh_do_new_mount_fc(mount_seen, NULL);
	tracepoint_synchronize_unregister();
}

static int prepare_credentials(void)
{
	if (operation_cred)
		return 0;
	activation_stage = "selinux-domain";
	operation_cred = otahook_prepare_cred();
	if (IS_ERR(operation_cred)) {
		int result = PTR_ERR(operation_cred);

		operation_cred = NULL;
		return result;
	}
	return 0;
}

/* Preflight is event handling, not stage execution. No mutations or retries. */
static bool originals_ready(const struct path *root)
{
	unsigned int index;

	for (index = 0; index < part_count; index++) {
		char name[sizeof(DEV_DIR "/by-name/") + PART_LEN];
		struct path path;
		bool ready;

		snprintf(name, sizeof(name), DEV_DIR "/by-name/%s", parts[index].part);
		if (lookup_root(root, name, LOOKUP_FOLLOW, &path))
			return false;
		ready = S_ISBLK(d_inode(path.dentry)->i_mode);
		path_put(&path);
		if (!ready)
			return false;
	}
	return true;
}

static int protect_once(const struct path *root)
{
	const struct cred *saved;
	unsigned int index;
	int result;

	lockdep_assert_held(&stage_lock);
	if (stage1_state)
		return stage1_result;
	WRITE_ONCE(stage1_state, 1);
	stop_node_trigger();
	pr_info("ksuota2: stage1 begin; fsnotify detached\n");
	result = prepare_credentials();
	if (result)
		goto done;
	saved = override_creds(operation_cred);
	activation_stage = "dev-directory";
	result = lookup_root(root, DEV_DIR, LOOKUP_DIRECTORY, &devdir);
	if (!result) {
		for (index = 0; index < part_count; index++) {
			struct protected_part *part = &parts[index];
			int error;

			activation_part = part->part;
			activation_stage = "resolve-partition";
			error = resolve_part(part, root);
			if (!error) {
				activation_stage = "hide-original";
				error = move_node(part->original, part->node, part->backup, NULL);
			}
			if (error) {
				pr_err("ksuota2: stage1 part=%s stage=%s failed=%d\n",
					part->part, activation_stage, error);
				if (!result)
					result = error;
				continue;
			}
			part->hidden = true;
			pr_info("ksuota2: protected %s: %s -> %s\n", part->part, part->node, part->backup);
		}
	}
	revert_creds(saved);
done:
	stage1_result = result;
	WRITE_ONCE(stage1_state, result ? 3 : 2);
	WRITE_ONCE(state, result ? result : 1);
	pr_info("ksuota2: stage1 end result=%d\n", result);
	return result;
}

static int redirect_once(const struct path *root)
{
	const struct cred *saved;
	unsigned int index;
	int result;

	lockdep_assert_held(&stage_lock);
	if (stage2_state)
		return stage2_result;
	WRITE_ONCE(stage2_state, 1);
	stop_mount_trigger();
	pr_info("ksuota2: stage2 begin; mount hook detached\n");
	if (!stage1_state)
		pr_info("ksuota2: stage2 completing missed stage1\n");
	result = protect_once(root);
	if (result)
		goto done;
	saved = override_creds(operation_cred);
	activation_stage = "register-block";
	result = register_blkdev(0, "ksuota2");
	if (result < 0)
		goto revert;
	block_major = result;
	for (index = 0; index < part_count; index++) {
		struct protected_part *part = &parts[index];

		activation_part = part->part;
		activation_stage = "geometry";
		result = part->geometry_error;
		if (result)
			goto revert;
		result = bind_loop(part, root);
		if (result)
			goto revert;
		activation_stage = "create-frontend";
		result = create_front(part, index);
		if (result)
			goto revert;
	}
	for (index = 0; index < part_count; index++) {
		activation_part = parts[index].part;
		activation_stage = "frontend-node";
		result = install_front(&parts[index]);
		if (result)
			break;
	}
revert:
	if (result)
		remove_fronts();
	revert_creds(saved);
done:
	stage2_result = result;
	WRITE_ONCE(stage2_state, result ? 3 : 2);
	WRITE_ONCE(state, result ? result : 2);
	if (result)
		pr_err("ksuota2: activation failed=%d stage=%s part=%s; originals stay hidden\n",
			result, activation_stage, activation_part);
	else
		pr_info("ksuota2: ACTIVE %u partitions; both triggers detached\n", part_count);
	return result;
}

static void activate_work(struct work_struct *work)
{
	const struct cred *saved;
	struct path root;
	struct path *captured;
	int result;

	mutex_lock(&stage_lock);
	if (READ_ONCE(stopping))
		goto unlock;
	captured = xchg(&pending_shadow, NULL);
	if (captured) {
		if (!shadow_root.mnt) {
			shadow_root = *captured;
		} else {
			path_put(captured);
		}
		kfree(captured);
	}
	result = initial_root(&root);
	if (result) {
		pr_err("ksuota2: initial root unavailable=%d\n", result);
		goto unlock;
	}
	if (shadow_root.mnt) {
		redirect_once(&root);
	} else if (!stage1_state) {
		/* Directory lookup after policy load needs the same credentials as
		 * the stages. Before policy load, only install bootstrap watches. */
		int cred_result = prepare_credentials();

		saved = operation_cred ? override_creds(operation_cred) : NULL;
		result = arm_node_trigger(&root);
		if (result)
			pr_err("ksuota2: fsnotify setup failed=%d; mount fallback available\n", result);
		if (!cred_result && originals_ready(&root))
			protect_once(&root);
		if (saved)
			revert_creds(saved);
	}
	path_put(&root);
unlock:
	mutex_unlock(&stage_lock);
}

static int parse_parts(void)
{
	char *copy, *cursor, *name;
	unsigned int index, offset;
	int result = -EINVAL;

	if (!shadow_dir || shadow_dir[0] != '/' || !shadow_dir[1] ||
		strlen(shadow_dir) >= PATH_MAX - PART_LEN - 5 ||
		shadow_dir[strlen(shadow_dir) - 1] == '/' || strstr(shadow_dir, "//") ||
		strstr(shadow_dir, "/../") || strstr(shadow_dir, "/./") ||
		!strcmp(strrchr(shadow_dir, '/'), "/.") ||
		!strcmp(strrchr(shadow_dir, '/'), "/..") || !protect)
		return -EINVAL;
	copy = kstrdup(protect, GFP_KERNEL);
	if (!copy)
		return -ENOMEM;
	cursor = copy;
	while ((name = strsep(&cursor, ","))) {
		if (!*name || strlen(name) >= PART_LEN || part_count == MAX_PROTECTED)
			goto out;
		for (offset = 0; name[offset]; offset++)
			if (!isalnum(name[offset]) && name[offset] != '_' && name[offset] != '-')
				goto out;
		for (index = 0; index < part_count; index++)
			if (!strcmp(name, parts[index].part))
				goto out;
		strscpy(parts[part_count].part, name, PART_LEN);
		snprintf(parts[part_count].front, DISK_NAME_LEN, "ksuota2_%u", part_count);
		part_count++;
	}
	result = part_count ? 0 : -EINVAL;
	out:
	kfree(copy);
	return result;
}

static int __init ksuota2_init(void)
{
	int result = parse_parts();

	if (result)
		return result;
	result = bioset_init(&clone_pool, 64, 0, BIOSET_NEED_RESCUER);
	if (result)
		return result;
	result = register_trace_android_vh_do_new_mount_fc(mount_seen, NULL);
	if (result) {
		bioset_exit(&clone_pool);
		return result;
	}
	WRITE_ONCE(hook_active, true);
	schedule_work(&activation);
	pr_info("ksuota2: event-driven protection armed; shadow mount=%s\n", shadow_dir);
	return 0;
}

static void __exit ksuota2_exit(void)
{
	const struct cred *saved;
	struct path *captured;

	WRITE_ONCE(stopping, true);
	mutex_lock(&stage_lock);
	stop_mount_trigger();
	stop_node_trigger();
	mutex_unlock(&stage_lock);
	cancel_work_sync(&activation);
	mutex_lock(&stage_lock);
	captured = xchg(&pending_shadow, NULL);
	if (captured) {
		path_put(captured);
		kfree(captured);
	}
	saved = operation_cred ? override_creds(operation_cred) : NULL;
	restore_all();
	release_all();
	if (saved)
		revert_creds(saved);
	if (operation_cred)
		put_cred(operation_cred);
	if (shadow_root.mnt)
		path_put(&shadow_root);
	bioset_exit(&clone_pool);
	mutex_unlock(&stage_lock);
	pr_info("ksuota2: unloaded\n");
}

module_init(ksuota2_init);
module_exit(ksuota2_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Early mount-triggered abl block redirection");
MODULE_IMPORT_NS(VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver);
