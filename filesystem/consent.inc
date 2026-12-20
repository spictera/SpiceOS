/* Included by the single-threaded filesystem service. */
#define CONSENT_QUEUE_SIZE 12
#define CONSENT_TIMEOUT_TICKS UINT64_C(600000000)

typedef struct {
	NotificationPrompt prompt;
	uint64_t owner, object, user, expires;
	SpiceFSOperation_t operation;
	char request_path[SPICE_FS_MAX_PATH + 1];
	NotificationDecision decision;
} PendingConsent;

static PendingConsent consents[CONSENT_QUEUE_SIZE];
static uint64_t consent_sequence;
static const SpiceFSRequest_t *consent_request;

static uint64_t ConsentTime(void)
{
	uint64_t now;
	__asm__ volatile("rdtime %0" : "=r"(now));
	return now;
}

static void ExpireConsents(uint64_t now)
{
	for (unsigned i = 0; i < CONSENT_QUEUE_SIZE; i++)
		if (consents[i].prompt.id && now >= consents[i].expires)
			consents[i].prompt.id = 0;
}

static int QueueConsent(const SpiceFSOnDiskEntry_t *entry, const SpiceFSMetadata_t *metadata,
                        uint8_t permission)
{
	const SpiceFSRequest_t *request = consent_request;
	if (!request || metadata->owner_id != WORKBENCH_USER_ID || metadata->object_id <= 1)
		return SPICE_FS_EACCES;

	uint64_t now = ConsentTime();
	ExpireConsents(now);
	PendingConsent *free = NULL;
	for (unsigned i = 0; i < CONSENT_QUEUE_SIZE; i++)
	{
		PendingConsent *slot = &consents[i];
		if (!slot->prompt.id)
		{
			if (!free) free = slot;
			continue;
		}
		if (slot->object != metadata->object_id || slot->user != current_credentials.user_id ||
		    slot->prompt.application_id != current_credentials.application_id ||
		    slot->prompt.permission != permission || slot->operation != request->operation ||
		    !NamesMatch(slot->prompt.path, entry->name) ||
		    !NamesMatch(slot->request_path, request->name))
			continue;

		if (!slot->decision) return SPICE_FS_ECONSENT;
		slot->prompt.id = 0;
		return slot->decision == NOTIFICATION_ALLOW_ONCE ? SPICE_FS_OK : SPICE_FS_EACCES;
	}
	if (!free) return SPICE_FS_ENOSPC;

	free->prompt = (NotificationPrompt){
		.id = ++consent_sequence,
		.application_id = current_credentials.application_id,
		.permission = permission,
		.is_directory = (entry->flags & SPICE_FS_FLAG_DIRECTORY) != 0,
	};
	CopyBytes(free->prompt.path, entry->name, sizeof(free->prompt.path));
	CopyBytes(free->request_path, request->name, sizeof(free->request_path));
	free->owner     = metadata->owner_id;
	free->user      = current_credentials.user_id;
	free->object    = metadata->object_id;
	free->operation = request->operation;
	free->decision  = 0;
	free->expires   = now + CONSENT_TIMEOUT_TICKS;
	return SPICE_FS_ECONSENT;
}

static bool ApplicationPermission(const SpiceFSApplicationPermission_t *entry, uint8_t permission)
{
	return permission == SPICE_FS_PERM_EXECUTE ? entry->execute == 1 :
		(entry->permissions & permission) != 0;
}

static int ChangeApplicationRule(SpiceFSApplicationPermission_t *entries, uint8_t *count,
                                 uint64_t app, uint8_t permission, bool add, bool inherit)
{
	unsigned i = 0;
	while (i < *count && entries[i].app_id != app) i++;
	if (i == *count)
	{
		if (!add) return SPICE_FS_OK;
		if (i == SPICE_FS_MAX_ACL_ENTRIES) return SPICE_FS_ENOSPC;
		entries[i] = (SpiceFSApplicationPermission_t){ .app_id = app };
		++*count;
	}
	SpiceFSApplicationPermission_t *rule = &entries[i];
	if (add)
	{
		bool other = (rule->permissions & ~permission) ||
			(rule->execute == 1 && permission != SPICE_FS_PERM_EXECUTE);
		if (other && rule->inherit_to_children != inherit) return SPICE_FS_EINVAL;
		rule->inherit_to_children = inherit;
	}
	if (permission == SPICE_FS_PERM_EXECUTE)
		rule->execute = add;
	else if (add)
		rule->permissions |= permission;
	else
		rule->permissions &= ~permission;
	if (!rule->permissions && rule->execute != 1)
	{
		*rule = entries[--*count];
		ClearBytes(&entries[*count], sizeof(*rule));
	}
	return SPICE_FS_OK;
}

static int HandleConsent(SpiceFSRequest_t *request)
{
	if (current_credentials.application_id != NOTIFICATION_SERVICE_ID ||
	    current_credentials.user_id != WORKBENCH_USER_ID ||
	    current_credentials.group_id != WORKBENCH_GROUP_ID)
		return SPICE_FS_EACCES;

	ExpireConsents(ConsentTime());
	PendingConsent *selected = NULL;
	for (unsigned i = 0; i < CONSENT_QUEUE_SIZE; i++)
	{
		PendingConsent *slot = &consents[i];
		if (!slot->prompt.id || slot->owner != current_credentials.user_id || slot->decision)
			continue;
		if (request->operation == SPICE_FS_CONSENT_NEXT)
		{
			if (!selected || slot->prompt.id < selected->prompt.id) selected = slot;
		}
		else if (slot->prompt.id == request->offset)
		{
			selected = slot;
			break;
		}
	}
	if (!selected) return SPICE_FS_ENOENT;

	if (request->operation == SPICE_FS_CONSENT_NEXT)
	{
		if (request->length < sizeof(NotificationPrompt) ||
		    !BufferIsValid(request->buffer, sizeof(NotificationPrompt)) ||
		    !(__builtin_cheri_perms_get(request->buffer) & __CHERI_CAP_PERMISSION_PERMIT_STORE__))
			return SPICE_FS_EINVAL;
		CopyBytes(request->buffer, &selected->prompt, sizeof(NotificationPrompt));
		return SPICE_FS_OK;
	}

	uint64_t decision = request->cursor;
	if (request->requested_permissions > 1) return SPICE_FS_EINVAL;
	bool inherit = request->requested_permissions != 0;
	if (decision < NOTIFICATION_ALLOW_ONCE || decision > NOTIFICATION_REVOKE_ALWAYS ||
	    (inherit && (!selected->prompt.is_directory || decision == NOTIFICATION_ALLOW_ONCE ||
	                decision == NOTIFICATION_REVOKE_ONCE)))
		return SPICE_FS_EINVAL;

	int index = FindEntry(selected->prompt.path);
	SpiceFSMetadata_t metadata;
	if (index >= 0)
	{
		int result = LoadMetadata(&directory->entries[index], &metadata);
		if (result != SPICE_FS_OK) return result;
	}
	if (index < 0 || metadata.object_id != selected->object || metadata.owner_id != selected->owner)
	{
		selected->prompt.id = 0;
		return SPICE_FS_ENOENT;
	}

	if (decision == NOTIFICATION_ALLOW_ONCE || decision == NOTIFICATION_REVOKE_ONCE)
	{
		selected->decision = (NotificationDecision)decision;
		return SPICE_FS_OK;
	}

	bool allow = decision == NOTIFICATION_ALLOW_ALWAYS;
	uint64_t app = selected->prompt.application_id;
	uint8_t permission = selected->prompt.permission;
	int result = ChangeApplicationRule(metadata.allowed_applications,
		&metadata.allowed_application_count, app, permission, allow, inherit);
	if (!result)
		result = ChangeApplicationRule(metadata.deny_applications,
			&metadata.denied_application_count, app, permission, !allow, inherit);
	if (!result)
		result = StoreMetadata(directory->entries[index].reserved, &metadata);
	if (!result) selected->prompt.id = 0;
	return result;
}
