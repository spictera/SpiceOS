/* UI-only gesture state. Filesystem work is sent as immutable background jobs. */
static DesktopWindow move_dialog;
static lv_obj_t *move_path_field,*move_dialog_status;
static FileJob *move_dialog_job;
static lv_obj_t *selection_box,*drag_preview,*drag_count_label,*drag_target_label;
static DirectoryItem *drag_item,*drop_item;
static int drag_mode,drag_start_x,drag_start_y,drag_content_x,drag_content_y,drag_did_move;
static unsigned marquee_phase;
static size_t preview_count;
static int preview_target;
static uint64_t drag_scroll_time;
volatile int32_t wb_drag_diagnostics[8];
static void GridDraw(void);
static size_t SelectedCount(void)
{
	size_t n = 0;
	for(size_t i = 0;i < directory_count;i++) n += directory_items[i]->selected != 0;
	return n;
}

static void ClearSelected(void)
{
	for(size_t i = 0;i < directory_count;i++) directory_items[i]->selected = 0;
	selected_item = last_clicked_item = NULL;
}

static void PlaceModels(int width)
{
	unsigned columns = width / ICON_CELL_W;

	if(!columns)columns=1;

	for(size_t i = 0;i < directory_count;i++)
		if(!directory_items[i]->positioned)
		{
			directory_items[i]->x = (i%columns) * ICON_CELL_W;
			directory_items[i]->y = (i/columns) * ICON_CELL_H;
		}
}

static void IconSpacePoint(int x,int y,int *cx,int *cy)
{
	lv_area_t a;
	lv_obj_get_coords(icon_space,&a);
	*cx = x - a.x1;
	*cy = y - a.y1;
}

static int ContainsObject(lv_obj_t *object,lv_obj_t *parent)
{
	while(object)
	{
		if(object == parent)return 1;

		object = lv_obj_get_parent(object);
	}
	return 0;
}

static void FileQueueOperation(FileJob *job)
{
	job->kind = FILE_OPERATION;
	job->next = NULL;

	if(operation_tail)operation_tail->next = job;
	else operation_head = job;

	operation_tail = job;
	file_status_until = FileTime() + 50000000;
	lv_label_set_text(status_label,job->operation == FILE_OP_MOVE ? "Moving selected items..." : "Saving icon positions...");
}

static FileJob *SelectedOperation(unsigned operation)
{
	size_t count = operation == FILE_OP_LAYOUT ? directory_count : SelectedCount();

	if(!count||count>SIZE_MAX/72)return NULL;

	FileJob *job = AllocVec(sizeof(*job),MEMF_CLEAR);

	if(!job)return NULL;

	job->payload = AllocVec(count*72,MEMF_CLEAR);

	if(!job->payload)
	{
		FreeVec(job);
		return NULL;
	}

	job->operation = operation;
	job->bytes     = count * 72;
	memcpy(job->path,path,64);
	WB_IconPosition *positions = job->payload;
	size_t n = 0;
	for(size_t i = 0;i < directory_count;i++)
		if(operation == FILE_OP_LAYOUT||directory_items[i]->selected)
		{
			memcpy(positions[n].name,directory_items[i]->info.name,64);
			positions[n].x = directory_items[i]->x;
			positions[n].y = directory_items[i]->y;
			n++;
		}
	return job;
}

static void FileOperationComplete(FileResult *result)
{
	wb_drag_diagnostics[4] = result->status;

	if(!result->status)
	{
		if(result->priority == FILE_OP_MOVE)
		{
			wb_drag_diagnostics[2]++;
			SpiceFSMove_t *moves = (SpiceFSMove_t *)result->data;
			int refresh = !strcmp(path,result->info.name);
			for(size_t i = 0;i < result->info.size;i++)
			{
				size_t from = strlen(moves[i].source),to = strlen(moves[i].destination);
				if(!strncmp(path,moves[i].source,from) && (path[from] == 0||path[from]=='/'))
				{
					char relocated[64];
					size_t tail = strlen(path+from);

					if(to + tail < 64)
					{
						memcpy(relocated,moves[i].destination,to);
						memcpy(relocated + to,path + from,tail + 1);
						memcpy(path,relocated,to + tail + 1);
						refresh = 1;
					}
				}
				char parent[64];
				memcpy(parent,moves[i].destination,64);
				char *slash = strrchr(parent,'/');

				if(slash)
				{
					if(slash == parent) slash[1] = 0;
					else *slash = 0;
				}
				if(!strcmp(path,parent)) refresh = 1;
			}
			if(refresh)ReadDirectory();

			lv_label_set_text_fmt(status_label,"Moved %u item(s).",(unsigned)result->info.size);
			uart_puts("Workbench: drag move completed\r\n");
		}
		else
		{
			wb_drag_diagnostics[3]++;

			if(!strcmp(path,result->info.name))
				lv_label_set_text(status_label,"Icon positions saved.");
			uart_puts("Workbench: icon positions saved\r\n");
		}
	}
	else
	{
		const char *reason = result->status == DOS_EEXIST ? "a destination name already exists" : result->status == DOS_EACCES ? "permission denied" : result->status == DOS_E2BIG ? "path is too long" : result->status == DOS_ENOSPC ? "not enough disk space" : "invalid destination or I/O error";
		lv_label_set_text_fmt(status_label,result->priority == FILE_OP_MOVE ? "Move failed: %s. No files were overwritten." : "Positions are session-only: %s.",reason);
		uart_puts("Workbench: drag operation failed\r\n");
	}
	file_status_until = FileTime() + 50000000;
}

static void SelectionDraw(lv_event_t *event)
{
	if(lv_event_get_code(event)!=LV_EVENT_DRAW_MAIN)return;

	lv_obj_t *object = lv_event_get_current_target(event);
	lv_area_t a;
	lv_obj_get_coords(object,&a);
	lv_layer_t *layer = lv_event_get_layer(event);
	lv_draw_line_dsc_t line;
	lv_draw_line_dsc_init(&line);
	line.width = 1;
	line.opa   = LV_OPA_COVER;
	int x1 = a.x1,y1 = a.y1,x2 = a.x2,y2 = a.y2;
	int starts[4][2] = {{x1,y1},{x2,y1},{x2,y2},{x1,y2}},ends[4][2]={{x2,y1},{x2,y2},{x1,y2},{x1,y1}};
	for(unsigned edge = 0;edge < 4;edge++)
	{
		int dx = ends[edge][0] - starts[edge][0],dy = ends[edge][1] - starts[edge][1],length = dx ? dx : dy;

		if(length < 0) length = -length;

		line.color = lv_color_white();
		line.p1 = (lv_point_precise_t)
		{
			starts[edge][0],starts[edge][1]};
			line.p2 = (lv_point_precise_t) { ends[edge][0],ends[edge][1]};
			lv_draw_line(layer,&line);
			line.color = lv_color_black();
			for(int at = -(int)marquee_phase;at < length;at+=6)
			{
				int begin = at < 0 ? 0 : at,end = at + 3;

				if(end > length) end = length;
				if(end <= begin) continue;

				line.p1 = (lv_point_precise_t){starts[edge][0]+(dx < 0 ? - begin : dx ? begin : 0),starts[edge][1] + (dy < 0 ? - begin : dy ? begin : 0)};
				line.p2 = (lv_point_precise_t){starts[edge][0]+(dx < 0 ? - end : dx ? end : 0),starts[edge][1] + (dy < 0 ? - end : dy ? end : 0)};
				lv_draw_line(layer,&line);
		}
	}
}

static void DragCancel(void)
{
	if(selection_box)lv_obj_add_flag(selection_box,LV_OBJ_FLAG_HIDDEN);
	if(drag_preview)
	{
		lv_obj_delete(drag_preview);
		drag_preview = NULL;
	}
	if(file_list)lv_obj_set_scroll_dir(file_list,LV_DIR_ALL);

	drag_mode = 0;
	drag_item = drop_item = NULL;
	wb_drag_diagnostics[0] = 0;
	wb_drag_diagnostics[5] = 0;
}

static void BeginMarquee(int x,int y)
{
	if (!icon_space || directory_loading) return;

	DragCancel();
	ClearSelected();
	drag_did_move = 1;
	drag_mode = 1;
	drag_start_x = x;
	drag_start_y = y;
	IconSpacePoint(x,y,&drag_content_x,&drag_content_y);
	lv_obj_set_scroll_dir(file_list,LV_DIR_NONE);

	if(!selection_box)
	{
		selection_box = lv_obj_create(lv_layer_top());
		lv_obj_remove_style_all(selection_box);
		lv_obj_remove_flag(selection_box,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_add_event_cb(selection_box,SelectionDraw,LV_EVENT_DRAW_MAIN,NULL);
	}

	lv_obj_set_pos(selection_box,x,y);
	lv_obj_set_size(selection_box,1,1);
	lv_obj_remove_flag(selection_box,LV_OBJ_FLAG_HIDDEN);
	lv_obj_move_foreground(selection_box);
	wb_drag_diagnostics[5] = 1;
	WB_LVGLRequestFrame();
}

static int DropDestination(int x,int y,char destination[64])
{
	lv_point_t point = {x,y};
	lv_obj_t *under = lv_indev_search_obj(lv_screen_active(),&point);
	drop_item = NULL;

	if(trash_gadget&&ContainsObject(under,trash_gadget))
	{
		strcpy(destination,"/Trash");
		return 2;
	}
	if(icons[0] && ContainsObject(under,icons[0]))
	{
		strcpy(destination,"/");
		return 2;
	}
	if(files_up_button && ContainsObject(under,files_up_button))
	{
		memcpy(destination,path,64);
		char *last = strrchr(destination,'/');

		if(last == destination) last[1] = 0;
		else if(last) *last = 0;

		return 2;
	}
	if(dock && ContainsObject(under,dock))
	{
		drop_item = NULL;
		return 3;
	}
	if(!ContainsObject(under,file_list))return 0;

	int cx,cy;
	IconSpacePoint(x,y,&cx,&cy);
	for(size_t i = 0;i < directory_count;i++)
	{
		DirectoryItem *item = directory_items[i];

		if(item->info.is_directory && !item->selected && cx >= item->x && cx<item->x + ICON_CELL_W && cy >= item->y && cy < item->y + ICON_CELL_H)
		{
			if(!FileJoin(destination,path,item->info.name)) return 0;

			drop_item = item;
			return 2;
		}
	}
	memcpy(destination,path,64);

	return 1;
}

static void BeginPreview(void)
{
	drag_preview = Box(lv_layer_top(),220,76,0xf4f4f4);
	lv_obj_set_style_text_font(drag_preview,&wb_font_12,0);
	lv_obj_set_style_border_width(drag_preview,1,0);
	lv_obj_set_style_radius(drag_preview,3,0);
	lv_obj_set_style_opa(drag_preview,LV_OPA_80,0);
	lv_obj_remove_flag(drag_preview,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
	unsigned n = 0;
	for(size_t i = 0;i < directory_count && n < 4;i++)
		if(directory_items[i]->selected)
		{
			DirectoryItem *item = directory_items[i];
			lv_obj_t *image = lv_image_create(drag_preview);
			lv_image_set_src(image,item->icon ? &item->image : FileIcon(&item->info));
			lv_obj_set_pos(image,5 + n* 17,5 + n * 4);
			n++;
		}

	preview_count = 0;
	preview_target = -1;
	drag_count_label = Label(drag_preview,"");
	lv_obj_set_pos(drag_count_label,90,12);
	lv_obj_set_width(drag_count_label,125);
	drag_target_label = Label(drag_preview,"");
	lv_obj_set_pos(drag_target_label,5,55);
	lv_obj_set_width(drag_target_label,210);
	lv_label_set_long_mode(drag_target_label,LV_LABEL_LONG_DOT);
	wb_drag_diagnostics[5] = 1;
}

/* Match the image and centered label positions used by GridDraw. */
static const lv_area_t icon_image_region = {32,4,63,35};
static const lv_area_t icon_label_region = {4,44,91,71};

static int IconRegionOverlaps(const lv_area_t *area,const lv_area_t *region,int x,int y)
{
	return area->x1 <= x + region->x2 && area->x2 >= x + region->x1 &&
	       area->y1 <= y + region->y2 && area->y2 >= y + region->y1;
}

static int MarqueeHitsIcon(const lv_area_t *marquee,const DirectoryItem *item)
{
	if(IconRegionOverlaps(marquee,&icon_image_region,item->x,item->y))return 1;
	if(!IconRegionOverlaps(marquee,&icon_label_region,item->x,item->y))return 0;

	int32_t width = lv_area_get_width(&icon_label_region);
	int32_t height = lv_area_get_height(&icon_label_region);
	lv_point_t text;
	lv_text_get_size(&text,item->info.name,lv_obj_get_style_text_font(icon_space,LV_PART_MAIN),
	                 lv_obj_get_style_text_letter_space(icon_space,LV_PART_MAIN),
	                 lv_obj_get_style_text_line_space(icon_space,LV_PART_MAIN),width,LV_TEXT_FLAG_NONE);
	if(text.x <= 0 || text.y <= 0)return 0;
	if(text.x > width)text.x = width;
	if(text.y > height)text.y = height;

	lv_area_t label = icon_label_region;
	label.x1 += (width - text.x) / 2;
	label.x2 = label.x1 + text.x - 1;
	label.y2 = label.y1 + text.y - 1;
	return IconRegionOverlaps(marquee,&label,item->x,item->y);
}

static void DragAdvance(int x,int y)
{
	if(!drag_mode)return;
	if(drag_mode == 2)
	{
		int dx = x - drag_start_x,dy = y-drag_start_y;

		if(dx * dx + dy * dy < 36)return;

		drag_mode = 3;
		drag_did_move = 1;
		last_clicked_item = NULL;
		BeginPreview();
	}
	if(drag_mode == 1)
	{
		int cx,cy;
		IconSpacePoint(x,y,&cx,&cy);
		int left = cx < drag_content_x ? cx : drag_content_x,right = cx > drag_content_x ? cx : drag_content_x;
		int top = cy < drag_content_y ? cy : drag_content_y,bottom = cy > drag_content_y ? cy : drag_content_y;
		lv_area_t space,view;
		lv_obj_get_coords(icon_space,&space);
		lv_obj_get_coords(file_list,&view);
		left += space.x1;
		right += space.x1;
		top += space.y1;
		bottom += space.y1;
		if(left < view.x1) left = view.x1;
		if(right > view.x2) right = view.x2;
		if(top < view.y1) top = view.y1;
		if(bottom > view.y2) bottom = view.y2;
		int has_area = right > left && bottom > top;
		lv_area_t marquee = {left - space.x1,top - space.y1,
		                     right - space.x1,bottom - space.y1};
		for(size_t i = 0;i < directory_count;i++)
		{
			DirectoryItem *item = directory_items[i];
			item->selected = has_area && MarqueeHitsIcon(&marquee,item);
		}
		if(right < left) right = left;
		if(bottom < top) bottom = top;
		lv_obj_set_pos(selection_box,left,top);
		lv_obj_set_size(selection_box,right-left+1,bottom-top+1);
		unsigned phase = (FileTime() / 1000000)%6;

		if(phase != marquee_phase)
		{
			marquee_phase = phase;
			lv_obj_invalidate(selection_box);
		}
	}
	else if(drag_mode == 3)
	{
		char destination[64];
		int target = DropDestination(x,y,destination);
		int gx = x + 14,gy = y + 14;

		if(gx > ScreenWidth() - 220) gx = ScreenWidth() - 220;
		if(gy > ScreenHeight() - 76) gy = ScreenHeight() - 76;

		lv_obj_set_pos(drag_preview,gx,gy);

		if(preview_target != target)
		{
			lv_obj_set_style_border_color(drag_preview,lv_color_hex(target ? 0x287c38 : 0xa43131),0);
			preview_target = target;
		}
		size_t count = SelectedCount();
		if(preview_count != count)
		{
			lv_label_set_text_fmt(drag_count_label,"Move %u item(s)",(unsigned)count);
			preview_count = count;
		}
		const char *label = !target ? "Drop onto a drawer or Trash" : target == 1 ? "Arrange in this drawer" : target == 3 ? "Add to toolbar" : destination;

		if(strcmp(lv_label_get_text(drag_target_label),label))
			lv_label_set_text(drag_target_label,label);
	}
	wb_drag_diagnostics[0] = drag_mode;
	wb_drag_diagnostics[1] = SelectedCount();
}

static void ArrangeSelected(int x,int y)
{
	int cx,cy;
	IconSpacePoint(x,y,&cx,&cy);
	int64_t dx = (int64_t)cx - drag_content_x,dy = (int64_t)cy - drag_content_y,minx = INT32_MAX,miny = INT32_MAX,maxx = 0,maxy = 0;
	for(size_t i = 0;i < directory_count;i++)
		if(directory_items[i]->selected)
		{
			DirectoryItem *item = directory_items[i];

			if(item->x < minx) minx = item->x;
			if(item->y < miny) miny = item->y;
			if(item->x > maxx) maxx = item->x;
			if(item->y > maxy) maxy = item->y;
		}

	if(minx + dx < 0) dx = -minx;
	if(miny + dy < 0) dy = -miny;
	if(maxx + dx >= INT32_MAX - ICON_CELL_W||maxy + dy >= INT32_MAX-ICON_CELL_H)return;

	for(size_t i = 0;i < directory_count;i++)
		if(directory_items[i]->selected)
		{
			directory_items[i]->x         += dx;
			directory_items[i]->y         += dy;
			directory_items[i]->positioned = 1;
		}

	for(size_t i = 0;i < directory_count;i++)
		directory_items[i]->positioned = 1;

	FileJob *job = SelectedOperation(FILE_OP_LAYOUT);

	if(job) FileQueueOperation(job);
	else lv_label_set_text(status_label,"Icon positions changed for this session; not enough memory to save.");
}

static void FinishDrag(int x,int y)
{
	DragAdvance(x,y);
	if(drag_mode == 3)
	{
		char destination[64];
		int target = DropDestination(x,y,destination);
		wb_drag_diagnostics[6] = target;

		if(target == 1) ArrangeSelected(x,y);
		else if(target == 3)
		{
			for(size_t i = 0;i < directory_count;i++)
				if(directory_items[i]->selected)
				{
					char full[128];
					if(FileJoin(full,path,directory_items[i]->info.name)) DockAddFile(full);
				}
		}
		else if(target == 2 && strcmp(path,destination))
		{
			FileJob *job = SelectedOperation(FILE_OP_MOVE);

			if(job)
			{
				memcpy(job->destination,destination,64);
				FileQueueOperation(job);
			}
			else lv_label_set_text(status_label,"Not enough memory to move selected items.");
		}
	}
	DragCancel();
	wb_drag_diagnostics[1] = SelectedCount();
	WB_LVGLRequestFrame();
}

static bool GestureNavigateDrawer(uint32_t key)
{
	if ((key != APP_MEDIA_PREVIOUS && key != APP_MEDIA_NEXT) || !directory_count || drag_mode)
		return false;

	size_t index = 0;
	while (index < directory_count && directory_items[index] != selected_item) ++index;

	if (index == directory_count) index = key == APP_MEDIA_NEXT ? 0 : directory_count - 1;
	else if (key == APP_MEDIA_NEXT && index + 1 < directory_count) ++index;
	else if (key == APP_MEDIA_PREVIOUS && index) --index;
	else return false;

	ClearSelected();
	selected_item = directory_items[index];
	selected_item->selected = 1;
	lv_label_set_text(status_label,selected_item->info.name);
	int x = lv_obj_get_scroll_x(file_list), y = lv_obj_get_scroll_y(file_list);
	int width = lv_obj_get_content_width(file_list), height = lv_obj_get_content_height(file_list);

	if (selected_item->x < x || selected_item->x + ICON_CELL_W > x + width) x = selected_item->x;
	if (selected_item->y < y || selected_item->y + ICON_CELL_H > y + height) y = selected_item->y;

	lv_obj_scroll_to(file_list,x,y,LV_ANIM_OFF);
	WB_LVGLRequestFrame();
	return true;
}

static void IconSelect(lv_event_t *event)
{
	DirectoryItem *item = lv_event_get_user_data(event);

	if(!item)return;

	lv_event_code_t code = lv_event_get_code(event);
	int x,y,down;
	WB_LVGLPointer(&x,&y,&down);

	if(code == LV_EVENT_HIT_TEST)
	{
		lv_hit_test_info_t *hit = lv_event_get_param(event);
		lv_area_t a;
		lv_obj_get_coords(lv_event_get_current_target(event),&a);
		int px = hit->point->x-a.x1,py = hit->point->y-a.y1;
		lv_area_t point = {px,py,px,py};
		hit->res = item->selected ||
		           IconRegionOverlaps(&point,&icon_image_region,0,0) ||
		           IconRegionOverlaps(&point,&icon_label_region,0,0);
		return;
	}
	if(code == LV_EVENT_PRESSED)
	{
		DragCancel();
		drag_did_move = 0;

		if(!item->selected)
		{
			ClearSelected();
			item->selected = 1;
		}

		selected_item = item;
		drag_item = item;
		drag_mode = 2;
		drag_start_x = x;
		drag_start_y = y;
		IconSpacePoint(x,y,&drag_content_x,&drag_content_y);
		lv_obj_set_scroll_dir(file_list,LV_DIR_NONE);
		WB_LVGLRequestFrame();
	}
	else if(code == LV_EVENT_PRESSING)
	{
		DragAdvance(x,y);
	}
	else if(code == LV_EVENT_RELEASED)
	{
		FinishDrag(x,y);
	}
	else if(code == LV_EVENT_PRESS_LOST||code==LV_EVENT_INDEV_RESET)
	{
		drag_did_move = 1;
		DragCancel();
	}
	else if(code == LV_EVENT_CLICKED)
	{
		if(drag_did_move)return;

		uint32_t now = WB_LVGLInputTime();
		int activate = selected_item == item && last_clicked_item == item && (uint32_t)(now-last_click_tick) <= 500;
		lv_indev_t *input = lv_indev_active();

		if(input && lv_indev_get_type(input) == LV_INDEV_TYPE_KEYPAD)activate = 1;
		if(!item->selected)
		{
			ClearSelected();
			item->selected = 1;
		}

		selected_item = item;
		last_clicked_item = activate ? NULL : item;
		last_click_tick = now;
		lv_label_set_text(status_label,item->info.name);

		if(activate)OpenEntry(&item->info);
	}
}

static void GridBackground(lv_event_t *event)
{
	lv_event_code_t code = lv_event_get_code(event);
	int x,y,down;WB_LVGLPointer(&x,&y,&down);

	if(code == LV_EVENT_PRESSED) BeginMarquee(x,y);
	else if(code == LV_EVENT_PRESSING) DragAdvance(x,y);
	else if(code == LV_EVENT_RELEASED) FinishDrag(x,y);
	else if(code == LV_EVENT_PRESS_LOST||code == LV_EVENT_INDEV_RESET) DragCancel();
}

static void DragTick(void)
{
	if(drag_mode)
	{
		int x,y,down;
		WB_LVGLPointer(&x,&y,&down);

		if(!down)
		{
			DragCancel();
			return;
		}

		DragAdvance(x,y);
		lv_area_t a;
		lv_obj_get_coords(file_list,&a);
		uint64_t now = FileTime();

		if(drag_mode != 2 && x >= a.x1 && x <= a.x2 && now - drag_scroll_time > 1000000)
		{
			if(y < a.y1 + 16 && y >= a.y1)
				lv_obj_scroll_by(file_list,0,24,LV_ANIM_OFF);
			else if(y > a.y2 - 16 && y <= a.y2)
				lv_obj_scroll_by(file_list,0,-24,LV_ANIM_OFF);
			drag_scroll_time = now;
		}
	}
	wb_drag_diagnostics[1] = SelectedCount();
}

static void CancelMoveDialog(void)
{
	if(move_dialog_job)
	{
		FileDisposeJob(move_dialog_job);
		move_dialog_job = NULL;
	}
}

static void ConfirmMove(lv_event_t *event)
{
	(void)event;

	if(!move_dialog_job)return;

	const char *destination = lv_textarea_get_text(move_path_field);
	size_t n = strlen(destination);

	if(!n||n >= 64||destination[0] != '/')
	{
		lv_label_set_text(move_dialog_status,"Enter an absolute directory path, such as /Documents.");
		return;
	}
	memcpy(move_dialog_job->destination,destination,n + 1);
	FileQueueOperation(move_dialog_job);
	move_dialog_job = NULL;
	lv_obj_add_flag(move_dialog.frame,LV_OBJ_FLAG_HIDDEN);
}

static void MoveToDialog(lv_event_t *event)
{
	(void)event;
	CancelMoveDialog();
	move_dialog_job = SelectedOperation(FILE_OP_MOVE);

	if(!move_dialog_job)
	{
		lv_label_set_text(status_label,"Select one or more icons first.");
		return;
	}

	int exists = move_dialog.frame != NULL;
	Window(&move_dialog,"Move selected items",120,110,400,200);
	move_dialog.on_close = CancelMoveDialog;

	if(!exists)
	{
		lv_obj_add_event_cb(move_dialog.frame,Geometry,LV_EVENT_SIZE_CHANGED,&move_dialog);
		lv_obj_set_flex_flow(move_dialog.content,LV_FLEX_FLOW_COLUMN);
		lv_obj_set_style_pad_all(move_dialog.content,8,0);
		lv_obj_set_style_pad_row(move_dialog.content,6,0);
		Label(move_dialog.content,"Destination directory");
		move_path_field=lv_textarea_create(move_dialog.content);
		lv_textarea_set_one_line(move_path_field,true);
		lv_obj_set_width(move_path_field,lv_pct(100));
		lv_obj_set_style_bg_opa(move_path_field,LV_OPA_COVER,0);
		lv_obj_set_style_bg_color(move_path_field,lv_color_white(),0);
		Button(move_dialog.content,"Move",100,ConfirmMove,NULL);
		move_dialog_status = Label(move_dialog.content,"");
		lv_obj_set_width(move_dialog_status,lv_pct(100));
	}

	lv_textarea_set_text(move_path_field,path);
	lv_label_set_text(move_dialog_status,"Existing destination names are never overwritten.");
}
