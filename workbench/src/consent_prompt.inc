static lv_obj_t *consent_overlay, *consent_inherit, *consent_status;
static NotificationPrompt consent_prompt;
static const NotificationDecision consent_choices[] = {
	NOTIFICATION_ALLOW_ONCE, NOTIFICATION_ALLOW_ALWAYS,
	NOTIFICATION_REVOKE_ONCE, NOTIFICATION_REVOKE_ALWAYS
};

static void ConsentChoice(lv_event_t *event)
{
	const NotificationDecision *choice = lv_event_get_user_data(event);
	bool persistent = *choice == NOTIFICATION_ALLOW_ALWAYS || *choice == NOTIFICATION_REVOKE_ALWAYS;
	bool inherit = persistent && consent_inherit && lv_obj_has_state(consent_inherit, LV_STATE_CHECKED);
	int result = dos->DecideConsent(consent_prompt.id, *choice, inherit);

	if (result && result != DOS_ENOENT)
	{
		lv_label_set_text_fmt(consent_status, "Could not save this decision (DOS error %d).", result);
		return;
	}
	lv_obj_delete_async(consent_overlay);
	consent_overlay = NULL;
}

static void PollConsent(lv_timer_t *timer)
{
	(void)timer;
	NotificationPrompt pending;
	int result = dos->NextConsent(&pending);
	if (consent_overlay)
	{
		if (result == DOS_OK && pending.id == consent_prompt.id) return;
		lv_obj_delete(consent_overlay);
		consent_overlay = NULL;
	}
	if (result != DOS_OK) return;
	consent_prompt = pending;

	consent_overlay = Box(lv_layer_top(), ScreenWidth(), ScreenHeight(), 0x111827);
	lv_obj_set_style_bg_opa(consent_overlay, LV_OPA_70, 0);
	lv_obj_add_flag(consent_overlay, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_remove_flag(consent_overlay, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_center(consent_overlay);

	int width = LV_MIN(470, ScreenWidth() - 24);
	lv_obj_t *panel = Box(consent_overlay, width, LV_SIZE_CONTENT, 0x22314b);
	lv_obj_set_style_pad_all(panel, 12, 0);
	lv_obj_set_style_pad_gap(panel, 8, 0);
	lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_center(panel);

	const char *operation = pending.permission == SPICE_FS_PERM_EXECUTE ? "execute" :
		pending.permission == SPICE_FS_PERM_CREATE ? "create an item in" :
		pending.permission == SPICE_FS_PERM_DELETE ? "delete" :
		pending.permission == SPICE_FS_PERM_UPDATE ? "update" :
		pending.is_directory ? "list" : "read";
	lv_obj_t *message = Label(panel, "");
	lv_obj_set_width(message, lv_pct(100));
	lv_label_set_text_fmt(message, "Application %llu wants to %s\nSYS:%s",
	                      (unsigned long long)pending.application_id, operation, pending.path);

	consent_inherit = NULL;
	if (pending.is_directory)
	{
		consent_inherit = lv_checkbox_create(panel);
		lv_checkbox_set_text(consent_inherit, "Apply to new descendants");
	}
	const char *labels[] = {"Allow this time", "Allow always", "Revoke this time", "Revoke always"};
	for (unsigned i = 0; i < sizeof(consent_choices) / sizeof(consent_choices[0]); i++)
		Button(panel, labels[i], width - 24, ConsentChoice, (void *)&consent_choices[i]);
	consent_status = Label(panel, "");
	lv_obj_set_width(consent_status, lv_pct(100));
}
