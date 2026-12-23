#include <linux/cred.h>
#include <linux/err.h>
#include <linux/random.h>
#include <linux/rcupdate.h>
#include <linux/security.h>
#include <linux/slab.h>
#include <linux/version.h>
#include <linux/vmalloc.h>

#include "avc_ss.h"
#include "objsec.h"
#include "security.h"
#include "ss/services.h"
#include "xfrm.h"
#include "otahook_policy.h"

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 12, 0) || LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
#error This policy adapter requires Android 6.12 SELinux internal headers
#endif

#define DOMAIN_RANDOM_BYTES 16
#define DOMAIN_NAME_SIZE (sizeof("_otahook_") + DOMAIN_RANDOM_BYTES * 2)
#define DOMAIN_CONTEXT_SIZE (DOMAIN_NAME_SIZE + sizeof("u:r::s0"))

static char domain_context[DOMAIN_CONTEXT_SIZE];

static void free_policy_copy(struct selinux_policy *policy)
{
	policydb_destroy(&policy->policydb);
	kfree(policy);
}

static int serialize_policy(struct policydb *database, void **data, size_t *length)
{
	size_t capacity = max_t(size_t, database->len, SZ_64K);
	struct policy_file file;
	void *buffer;
	int result;
	unsigned int attempt;

	for (attempt = 0; attempt < 8 && capacity <= SZ_64M; attempt++) {
		buffer = vzalloc(capacity);
		if (!buffer)
			return -ENOMEM;
		file.data = buffer;
		file.len = capacity;
		result = policydb_write(database, &file);
		if (!result) {
			__le32 *header = buffer;
			size_t config_offset = 2 * sizeof(__le32) +
				le32_to_cpu(header[1]) + sizeof(__le32);
			u32 config;

			*length = capacity - file.len;
			if (*length < config_offset + sizeof(__le32)) {
				vfree(buffer);
				return -EINVAL;
			}
			memcpy(&config, buffer + config_offset, sizeof(config));
			config = le32_to_cpu((__force __le32)config);
			if (database->android_netlink_route)
				config |= POLICYDB_CONFIG_ANDROID_NETLINK_ROUTE;
			if (database->android_netlink_getneigh)
				config |= POLICYDB_CONFIG_ANDROID_NETLINK_GETNEIGH;
			config = (__force u32)cpu_to_le32(config);
			memcpy(buffer + config_offset, &config, sizeof(config));
			*data = buffer;
			return 0;
		}
		vfree(buffer);
		if (result != -EINVAL)
			return result;
		capacity *= 2;
	}
	return -E2BIG;
}

static struct selinux_policy *copy_policy(struct selinux_policy *original)
{
	struct selinux_policy *copy;
	struct policy_file file;
	void *data;
	size_t length;
	int result;

	result = serialize_policy(&original->policydb, &data, &length);
	if (result) {
		pr_err("ksuota2: policy serialize-original=%d\n", result);
		return ERR_PTR(result);
	}
	copy = kmemdup(original, sizeof(*copy), GFP_KERNEL);
	if (!copy) {
		vfree(data);
		return ERR_PTR(-ENOMEM);
	}
	memset(&copy->policydb, 0, sizeof(copy->policydb));
	file.data = data;
	file.len = length;
	result = policydb_read(&copy->policydb, &file);
	vfree(data);
	if (result) {
		pr_err("ksuota2: policy deserialize=%d length=%zu\n", result, length);
		kfree(copy);
		return ERR_PTR(result);
	}
	copy->policydb.len = length;
	return copy;
}

static int add_domain(struct policydb *database, const char *name)
{
	struct type_datum *domain, *trusted, *type;
	struct role_datum *role;
	struct ebitmap *attributes;
	struct type_datum **types;
	char **names, *key;
	u32 count = database->p_types.nprim;
	int result;

	if (!count || count >= U16_MAX)
		return -E2BIG;
	if (symtab_search(&database->p_types, name))
		return -EEXIST;
	domain = symtab_search(&database->p_types, "domain");
	trusted = symtab_search(&database->p_types, "mlstrustedsubject");
	role = symtab_search(&database->p_roles, "r");
	if (!domain || !domain->attribute || !role || (trusted && !trusted->attribute)) {
		pr_err("ksuota2: policy prerequisites domain=%d attribute=%d role=%d trusted=%d\n",
			!!domain, domain ? domain->attribute : 0, !!role, !!trusted);
		return -EINVAL;
	}
	attributes = kvcalloc(count + 1, sizeof(*attributes), GFP_KERNEL);
	types = kvcalloc(count + 1, sizeof(*types), GFP_KERNEL);
	names = kvcalloc(count + 1, sizeof(*names), GFP_KERNEL);
	type = kzalloc(sizeof(*type), GFP_KERNEL);
	key = kstrdup(name, GFP_KERNEL);
	result = -ENOMEM;
	if (!attributes || !types || !names || !type || !key)
		goto free_allocations;
	memcpy(attributes, database->type_attr_map_array, count * sizeof(*attributes));
	memcpy(types, database->type_val_to_struct, count * sizeof(*types));
	memcpy(names, database->sym_val_to_name[SYM_TYPES], count * sizeof(*names));
	type->value = count + 1;
	type->primary = 1;
	result = symtab_insert(&database->p_types, key, type);
	if (result)
		goto free_allocations;
	types[count] = type;
	names[count] = key;
	kvfree(database->type_attr_map_array);
	kvfree(database->type_val_to_struct);
	kvfree(database->sym_val_to_name[SYM_TYPES]);
	database->type_attr_map_array = attributes;
	database->type_val_to_struct = types;
	database->sym_val_to_name[SYM_TYPES] = names;
	database->p_types.nprim = count + 1;
	result = ebitmap_set_bit(&attributes[count], count, 1);
	if (!result)
		result = ebitmap_set_bit(&attributes[count], domain->value - 1, 1);
	if (!result && trusted)
		result = ebitmap_set_bit(&attributes[count], trusted->value - 1, 1);
	if (!result)
		result = ebitmap_set_bit(&role->types, count, 1);
	if (!result)
		result = ebitmap_set_bit(&database->permissive_map, count + 1, 1);
	return result;

free_allocations:
	kvfree(attributes);
	kvfree(types);
	kvfree(names);
	kfree(type);
	kfree(key);
	return result;
}

static int create_domain(void)
{
	struct selinux_policy *original, *replacement;
	char name[DOMAIN_NAME_SIZE];
	u8 random[DOMAIN_RANDOM_BYTES];
	void *serialized;
	size_t length;
	int result;
	unsigned int attempt;

	if (!selinux_initialized() || !rng_is_initialized())
		return -EAGAIN;
	mutex_lock(&selinux_state.policy_mutex);
	original = rcu_dereference_protected(selinux_state.policy,
				lockdep_is_held(&selinux_state.policy_mutex));
	if (!original) {
		result = -EAGAIN;
		goto unlock;
	}
	replacement = copy_policy(original);
	if (IS_ERR(replacement)) {
		result = PTR_ERR(replacement);
		goto unlock;
	}
	for (attempt = 0; attempt < 4; attempt++) {
		get_random_bytes(random, sizeof(random));
		snprintf(name, sizeof(name), "_otahook_%*phN", (int)sizeof(random), random);
		if (!symtab_search(&replacement->policydb.p_types, name))
			break;
	}
	result = attempt == 4 ? -EEXIST : add_domain(&replacement->policydb, name);
	if (result) {
		pr_err("ksuota2: policy add-domain=%d\n", result);
		goto free_replacement;
	}
	result = serialize_policy(&replacement->policydb, &serialized, &length);
	if (result) {
		pr_err("ksuota2: policy serialize-new=%d\n", result);
		goto free_replacement;
	}
	vfree(serialized);
	replacement->policydb.len = length;
	replacement->latest_granting = original->latest_granting + 1;
	rcu_assign_pointer(selinux_state.policy, replacement);
	synchronize_rcu();
	free_policy_copy(original);
	avc_ss_reset(replacement->latest_granting);
	selnl_notify_policyload(replacement->latest_granting);
	selinux_status_update_policyload(replacement->latest_granting);
	selinux_xfrm_notify_policyload();
	snprintf(domain_context, sizeof(domain_context), "u:r:%s:s0", name);
	pr_info("ksuota2: created independent permissive domain %s; global enforcing=%d\n",
		domain_context, enforcing_enabled());
	result = 0;
	goto unlock;

free_replacement:
	free_policy_copy(replacement);
unlock:
	mutex_unlock(&selinux_state.policy_mutex);
	return result;
}

const struct cred *otahook_prepare_cred(void)
{
	struct cred *credentials;
	struct task_security_struct *security;
	u32 sid;
	int result;

	if (!domain_context[0]) {
		result = create_domain();
		if (result)
			return ERR_PTR(result);
	}
	result = security_secctx_to_secid(domain_context, strlen(domain_context), &sid);
	if (result || !sid) {
		pr_err("ksuota2: policy context-resolution=%d sid=%u\n", result, sid);
		return ERR_PTR(result ? result : -EINVAL);
	}
	credentials = prepare_creds();
	if (!credentials)
		return ERR_PTR(-ENOMEM);
	security = selinux_cred(credentials);
	security->sid = sid;
	security->exec_sid = 0;
	security->create_sid = 0;
	security->keycreate_sid = 0;
	security->sockcreate_sid = 0;
	return credentials;
}
