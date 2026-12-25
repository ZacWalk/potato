/* wv_paint.c - The paint walk: the box tree in CSS 2.1 Appendix E order (backgrounds, floats, inline content,
   positioned boxes by z-index), recorded into a display list that the document replays at a scroll offset; list
   markers and backgrounds; and hit testing, which walks the same order. */

#include "wv_internal.h"

/* ---- The display list -------------------------------------------------------------------------------------- */

static wv_pos moved(wv_pos pos, int dx, int dy)
{
	pos.x += dx;
	pos.y += dy;
	return pos;
}

const wv_pos* wv_list_everything(void)
{
	static const wv_pos all = {-100000000, -100000000, 200000000, 200000000};
	return &all;
}

static void push_item(wv_display_list* l, wv_pos pos, wv_item_kind type, bool valid_x, bool valid_y, uint32_t index)
{
	wv_item item;
	item.pos = pos;
	item.type = (uint8_t)type;
	item.fixed = l->fixed > 0;
	item.valid_x = valid_x;
	item.valid_y = valid_y;
	item.index = index;
	(void)WV_PUSH(l->arena, &l->items, item);
}

void wv_list_draw_text(wv_display_list* l, const char* text, size_t len, wv_font font, wv_color color, wv_pos pos)
{
	const wv_text_item t = {text, len, font, color};
	if (WV_PUSH(l->arena, &l->texts, t))
	{
		push_item(l, pos, WV_ITEM_TEXT, false, false, l->texts.len - 1);
	}
}

void wv_list_draw_background(wv_display_list* l, const wv_background_paint* bg)
{
	if (WV_PUSH(l->arena, &l->backgrounds, *bg))
	{
		/* The root's background fills the canvas, wherever the page is scrolled to. */
		push_item(l, bg->is_root ? *wv_list_everything() : bg->border_box, WV_ITEM_BACKGROUND, false, false,
		          l->backgrounds.len - 1);
	}
}

void wv_list_draw_borders(wv_display_list* l, const wv_borders* borders, wv_pos pos, bool root)
{
	wv_borders_item b;
	b.borders = *borders;
	b.root = root;
	if (WV_PUSH(l->arena, &l->borders, b))
	{
		push_item(l, pos, WV_ITEM_BORDERS, false, false, l->borders.len - 1);
	}
}

void wv_list_draw_marker(wv_display_list* l, const wv_list_marker* marker)
{
	if (WV_PUSH(l->arena, &l->markers, *marker))
	{
		push_item(l, marker->pos, WV_ITEM_MARKER, false, false, l->markers.len - 1);
	}
}

void wv_list_set_clip(wv_display_list* l, wv_pos pos, bool valid_x, bool valid_y)
{
	push_item(l, pos, WV_ITEM_CLIP, valid_x, valid_y, 0);
}

void wv_list_del_clip(wv_display_list* l)
{
	const wv_pos none = {0, 0, 0, 0};
	push_item(l, none, WV_ITEM_UNCLIP, false, false, 0);
}

void wv_list_clear(wv_display_list* l)
{
	l->items.len = 0;
	l->texts.len = 0;
	l->backgrounds.len = 0;
	l->borders.len = 0;
	l->markers.len = 0;
	l->fixed = 0;
}

void wv_list_replay(const wv_display_list* l, wv_renderer* r, int x, int y, const wv_pos* clip)
{
	r->visible = clip;
	for (uint32_t i = 0; i < l->items.len; i++)
	{
		const wv_item* item = &l->items.p[i];
		const int dx = item->fixed ? 0 : x;
		const int dy = item->fixed ? 0 : y;
		const wv_pos pos = moved(item->pos, dx, dy);

		if (item->type == WV_ITEM_CLIP)
		{
			wv_renderer_set_clip(r, pos, item->valid_x, item->valid_y);
			if (r->arena->failed)
			{
				return;
			}
			continue;
		}
		if (item->type == WV_ITEM_UNCLIP)
		{
			wv_renderer_del_clip(r);
			continue;
		}
		if (!wv_pos_touches(pos, clip))
		{
			continue;
		}

		switch ((wv_item_kind)item->type)
		{
		case WV_ITEM_TEXT:
		{
			const wv_text_item* text = &l->texts.p[item->index];
			wv_renderer_draw_text(r, text->text, text->len, text->font, text->color, pos);
		}
		break;
		case WV_ITEM_BACKGROUND:
		{
			wv_background_paint bg = l->backgrounds.p[item->index];
			bg.clip_box = moved(bg.clip_box, dx, dy);
			bg.origin_box = moved(bg.origin_box, dx, dy);
			bg.border_box = moved(bg.border_box, dx, dy);
			bg.position_x += dx;
			bg.position_y += dy;
			wv_renderer_draw_background(r, &bg);
		}
		break;
		case WV_ITEM_BORDERS:
		{
			const wv_borders_item* borders = &l->borders.p[item->index];
			wv_renderer_draw_borders(r, &borders->borders, pos, borders->root);
		}
		break;
		case WV_ITEM_MARKER:
		{
			wv_list_marker marker = l->markers.p[item->index];
			marker.pos = pos;
			wv_renderer_draw_marker(r, &marker);
		}
		break;
		case WV_ITEM_CLIP:
		case WV_ITEM_UNCLIP: break;
		}
	}
}

/* ---- The paint walk ---------------------------------------------------------------------------------------- */

/* Whether a side of a border draws anything, as wv_renderer_draw_borders decides. */
static bool side_paints(const wv_border* side)
{
	return wv_length_val(&side->width) != 0 && side->style > WV_BORDER_STYLE_HIDDEN;
}

static bool borders_paint(const wv_borders* borders)
{
	return side_paints(&borders->left) || side_paints(&borders->right) || side_paints(&borders->top) ||
	       side_paints(&borders->bottom);
}

static bool image_stand_in(const wv_image* img)
{
	const wv_host* h = wv_current_host();
	return img && h && h->image_stand_in && h->image_stand_in(h->ctx, img);
}

static bool overflow_clips(const wv_box* b)
{
	return b->css->overflow > WV_OVERFLOW_VISIBLE;
}

const wv_background* wv_box_get_background(const wv_box* b, bool own_only)
{
	const wv_background* bg = &b->css->bg;
	const bool empty = (!bg->image || !bg->image[0]) && !bg->color.alpha;
	if (own_only)
	{
		/* Its own background, unless that is empty. */
		return empty ? NULL : bg;
	}

	if (empty)
	{
		/* The root's (<html>'s) is the body's when it has none of its own. */
		if (!b->parent)
		{
			for (uint32_t i = 0; i < b->children.len; i++)
			{
				if (wv_box_is_body(b->children.p[i]))
				{
					return wv_box_get_background(b->children.p[i], true);
				}
			}
		}
		return NULL;
	}

	/* The body's background is drawn by its parent when the parent has none of its own. */
	if (wv_box_is_body(b) && b->parent && !wv_box_get_background(b->parent, true))
	{
		return NULL;
	}
	return bg;
}

static void init_background_paint(const wv_box* b, wv_pos pos, wv_background_paint* bg_paint, const wv_background* bg)
{
	if (!bg)
	{
		return;
	}

	bg_paint->attachment = bg->attachment;
	/* A stand-in for a picture the host cannot draw is no background. */
	const wv_image* image = wv_doc_find_image(b->doc, bg->image, bg->baseurl);
	if (image && !image_stand_in(image))
	{
		bg_paint->image = image;
	}
	bg_paint->repeat = bg->repeat;
	bg_paint->color = bg->color;

	const wv_pos content_box = pos;
	wv_pos padding_box = pos;
	wv_pos_add_margins(&padding_box, b->padding);
	wv_pos border_box = padding_box;
	wv_pos_add_margins(&border_box, b->borders);

	switch (bg->clip)
	{
	case WV_BACKGROUND_BOX_PADDING: bg_paint->clip_box = padding_box; break;
	case WV_BACKGROUND_BOX_CONTENT: bg_paint->clip_box = content_box; break;
	case WV_BACKGROUND_BOX_BORDER: bg_paint->clip_box = border_box; break;
	}

	switch (bg->origin)
	{
	case WV_BACKGROUND_BOX_BORDER: bg_paint->origin_box = border_box; break;
	case WV_BACKGROUND_BOX_CONTENT: bg_paint->origin_box = content_box; break;
	case WV_BACKGROUND_BOX_PADDING: bg_paint->origin_box = padding_box; break;
	}

	if (bg_paint->image)
	{
		bg_paint->image_size = wv_image_size(bg_paint->image);

		if (bg_paint->image_size.width && bg_paint->image_size.height)
		{
			wv_size img_new_sz = bg_paint->image_size;
			const double img_ar_width = (double)bg_paint->image_size.width / (double)bg_paint->image_size.height;
			const double img_ar_height = (double)bg_paint->image_size.height / (double)bg_paint->image_size.width;
			const wv_pos origin = bg_paint->origin_box;

			if (wv_length_is_predefined(&bg->position.width))
			{
				switch ((wv_background_size)wv_length_predef(&bg->position.width))
				{
				case WV_BACKGROUND_SIZE_CONTAIN:
					if (wv_px_d((double)origin.width * img_ar_height) <= origin.height)
					{
						img_new_sz.width = origin.width;
						img_new_sz.height = wv_px_d((double)origin.width * img_ar_height);
					}
					else
					{
						img_new_sz.height = origin.height;
						img_new_sz.width = wv_px_d((double)origin.height * img_ar_width);
					}
					break;
				case WV_BACKGROUND_SIZE_COVER:
					if (wv_px_d((double)origin.width * img_ar_height) >= origin.height)
					{
						img_new_sz.width = origin.width;
						img_new_sz.height = wv_px_d((double)origin.width * img_ar_height);
					}
					else
					{
						img_new_sz.height = origin.height;
						img_new_sz.width = wv_px_d((double)origin.height * img_ar_width);
					}
					break;
				case WV_BACKGROUND_SIZE_AUTO:
					if (!wv_length_is_predefined(&bg->position.height))
					{
						img_new_sz.height = wv_length_size(&bg->position.height, origin.height);
						img_new_sz.width = wv_px_d((double)img_new_sz.height * img_ar_width);
					}
					break;
				}
			}
			else
			{
				img_new_sz.width = wv_length_size(&bg->position.width, origin.width);
				if (wv_length_is_predefined(&bg->position.height))
				{
					img_new_sz.height = wv_px_d((double)img_new_sz.width * img_ar_height);
				}
				else
				{
					img_new_sz.height = wv_length_size(&bg->position.height, origin.height);
				}
			}

			bg_paint->image_size = img_new_sz;
			bg_paint->position_x = origin.x +
			                       wv_length_calc_percent(&bg->position.x, origin.width - bg_paint->image_size.width);
			bg_paint->position_y = origin.y +
			                       wv_length_calc_percent(&bg->position.y, origin.height - bg_paint->image_size.height);
		}
	}
	bg_paint->border_radius = b->css->borders.radius;
	bg_paint->border_box = border_box;
	bg_paint->is_root = !b->parent;
}

static void draw_background(wv_box* b, wv_display_list* list, int x, int y, const wv_pos* clip)
{
	const wv_computed* cs = b->css;
	wv_pos pos = b->pos;
	pos.x += x;
	pos.y += y;

	wv_pos el_pos = pos;
	wv_pos_add_margins(&el_pos, b->padding);
	wv_pos_add_margins(&el_pos, b->borders);

	if (cs->display != WV_DISPLAY_INLINE && cs->display != WV_DISPLAY_TABLE_ROW)
	{
		if (wv_pos_touches(el_pos, clip))
		{
			const wv_background* bg = wv_box_get_background(b, false);
			if (bg)
			{
				wv_background_paint bg_paint;
				memset(&bg_paint, 0, sizeof bg_paint);
				init_background_paint(b, pos, &bg_paint, bg);
				wv_list_draw_background(list, &bg_paint);
			}
			if (borders_paint(&cs->borders))
			{
				wv_list_draw_borders(list, &cs->borders, el_pos, !b->parent);
			}
		}
		return;
	}

	const wv_background* bg = wv_box_get_background(b, false);
	if (!bg && !borders_paint(&cs->borders))
	{
		return;
	}

	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	wv_pos_vec boxes = {0};
	wv_box_get_inline_boxes(b, &boxes, scratch);

	wv_background_paint bg_paint;
	memset(&bg_paint, 0, sizeof bg_paint);
	for (uint32_t i = 0; i < boxes.len; i++)
	{
		wv_pos* box = &boxes.p[i];
		box->x += x;
		box->y += y;
		if (!wv_pos_touches(*box, clip))
		{
			continue;
		}

		wv_pos content_box = *box;
		wv_pos_sub_margins(&content_box, b->borders);
		wv_pos_sub_margins(&content_box, b->padding);

		if (bg)
		{
			init_background_paint(b, content_box, &bg_paint, bg);
		}

		const bool first = i == 0;
		const bool last = i + 1 == boxes.len;
		wv_borders bdr;
		memset(&bdr, 0, sizeof bdr);

		/* The left corners round the first box, the right corners the last. */
		if (first)
		{
			bdr.radius.bottom_left_x = cs->borders.radius.bottom_left_x;
			bdr.radius.bottom_left_y = cs->borders.radius.bottom_left_y;
			bdr.radius.top_left_x = cs->borders.radius.top_left_x;
			bdr.radius.top_left_y = cs->borders.radius.top_left_y;
		}
		if (last)
		{
			bdr.radius.bottom_right_x = cs->borders.radius.bottom_right_x;
			bdr.radius.bottom_right_y = cs->borders.radius.bottom_right_y;
			bdr.radius.top_right_x = cs->borders.radius.top_right_x;
			bdr.radius.top_right_y = cs->borders.radius.top_right_y;
		}

		bdr.top = cs->borders.top;
		bdr.bottom = cs->borders.bottom;
		if (first)
		{
			bdr.left = cs->borders.left;
		}
		if (last)
		{
			bdr.right = cs->borders.right;
		}

		if (bg)
		{
			bg_paint.border_radius = bdr.radius;
			wv_list_draw_background(list, &bg_paint);
		}
		if (borders_paint(&bdr))
		{
			wv_list_draw_borders(list, &bdr, *box, false);
		}
	}
	dd_arena_restore(scratch, mark);
}

static void draw_list_marker(wv_box* b, wv_display_list* list, wv_pos pos)
{
	const wv_box* marker = b->marker;
	const wv_computed* cs = b->css;
	wv_list_marker lm;
	memset(&lm, 0, sizeof lm);
	lm.color = cs->inherited.color;
	lm.marker_type = wv_box_marker_style(b);
	lm.pos = marker->pos;
	lm.pos.x += pos.x;
	lm.pos.y += pos.y;
	if (marker->text && marker->text_len)
	{
		lm.text = marker->text;
		lm.font = cs->font;
	}
	else if (cs->inherited.list_style_image && cs->inherited.list_style_image[0])
	{
		/* The display list outlives the scratch arena: the URL is the paint arena's. */
		lm.image = wv_css_parse_url(list->arena, cs->inherited.list_style_image);
		lm.baseurl = cs->inherited.list_style_image_baseurl;
	}
	wv_list_draw_marker(list, &lm);
}

void wv_box_draw(wv_box* b, wv_display_list* list, int x, int y, const wv_pos* clip)
{
	wv_pos pos = b->pos;
	pos.x += x;
	pos.y += y;

	if (b->type == WV_EL_TEXT || b->type == WV_EL_SPACE)
	{
		if (wv_box_is_white_space(b) && !b->draw_spaces)
		{
			return;
		}
		if (wv_pos_touches(pos, clip))
		{
			const wv_font font = wv_box_get_font(b, NULL);
			size_t len = 0;
			const char* text = wv_box_draw_text(b, &len);
			wv_list_draw_text(list, text, len, font, b->css->inherited.color, pos);
		}
	}
	else if (b->type == WV_EL_IMAGE)
	{
		draw_background(b, list, x, y, clip);

		if (wv_pos_touches(pos, clip))
		{
			wv_background_paint bg;
			memset(&bg, 0, sizeof bg);
			bg.image = wv_doc_find_image(b->doc, wv_box_image_src(b), NULL);
			bg.clip_box = pos;
			bg.origin_box = pos;
			bg.border_box = pos;
			wv_pos_add_margins(&bg.border_box, b->padding);
			wv_pos_add_margins(&bg.border_box, b->borders);
			bg.repeat = WV_BACKGROUND_REPEAT_NO_REPEAT;
			bg.image_size.width = pos.width;
			bg.image_size.height = pos.height;
			bg.border_radius = b->css->borders.radius;
			bg.position_x = pos.x;
			bg.position_y = pos.y;
			wv_list_draw_background(list, &bg);
		}
	}
	else
	{
		draw_background(b, list, x, y, clip);

		if (b->marker)
		{
			if (overflow_clips(b))
			{
				wv_list_set_clip(list, pos, true, true);
			}
			draw_list_marker(b, list, pos);
			if (overflow_clips(b))
			{
				wv_list_del_clip(list);
			}
		}
	}
}

static void draw_children(wv_box* b, wv_display_list* list, int x, int y, const wv_pos* clip, wv_draw_flag flag,
                          int zindex);

static void draw_table_children(wv_box* b, wv_display_list* list, wv_pos pos, const wv_pos* clip, wv_draw_flag flag,
                                int zindex)
{
	wv_table_grid* g = wv_box_grid(b);
	if (!g)
	{
		return;
	}
	for (int row = 0; row < g->rows_count; row++)
	{
		if (flag == WV_DRAW_BLOCK && (uint32_t)row < g->rows.len && g->rows.p[row].el_row)
		{
			draw_background(g->rows.p[row].el_row, list, pos.x, pos.y, clip);
		}
		for (int col = 0; col < g->cols_count; col++)
		{
			const wv_table_cell* cell = &g->cells.p[row].p[col];
			if (cell->el)
			{
				if (flag == WV_DRAW_BLOCK)
				{
					wv_box_draw(cell->el, list, pos.x, pos.y, clip);
				}
				draw_children(cell->el, list, pos.x, pos.y, clip, flag, zindex);
			}
		}
	}
}

static void draw_children(wv_box* b, wv_display_list* list, int x, int y, const wv_pos* clip, wv_draw_flag flag,
                          int zindex)
{
	wv_pos pos = b->pos;
	pos.x += x;
	pos.y += y;

	if (b->css->display == WV_DISPLAY_TABLE)
	{
		draw_table_children(b, list, pos, clip, flag, zindex);
		return;
	}

	if (overflow_clips(b))
	{
		wv_list_set_clip(list, pos, true, true);
	}

	const wv_pos browser_wnd = b->doc->client_pos;

	for (uint32_t i = 0; i < b->children.len; i++)
	{
		wv_box* el = b->children.p[i];
		if (!wv_box_is_visible(el))
		{
			continue;
		}
		bool descend = true;
		switch (flag)
		{
		case WV_DRAW_POSITIONED:
			if (wv_box_is_positioned(el) && wv_box_zindex(el) == zindex)
			{
				if (wv_box_position(el, NULL) == WV_ELEMENT_POSITION_FIXED)
				{
					list->fixed++;
					wv_box_draw(el, list, browser_wnd.x, browser_wnd.y, clip);
					wv_box_draw_stacking_context(el, list, browser_wnd.x, browser_wnd.y, clip, true);
					list->fixed--;
				}
				else
				{
					wv_box_draw(el, list, pos.x, pos.y, clip);
					wv_box_draw_stacking_context(el, list, pos.x, pos.y, clip, true);
				}
				descend = false;
			}
			break;
		case WV_DRAW_BLOCK:
			if (!wv_box_is_inline_box(el) && wv_box_float(el) == WV_FLOAT_NONE && !wv_box_is_positioned(el))
			{
				wv_box_draw(el, list, pos.x, pos.y, clip);
			}
			break;
		case WV_DRAW_FLOATS:
			if (wv_box_float(el) != WV_FLOAT_NONE && !wv_box_is_positioned(el))
			{
				wv_box_draw(el, list, pos.x, pos.y, clip);
				wv_box_draw_stacking_context(el, list, pos.x, pos.y, clip, false);
				descend = false;
			}
			break;
		case WV_DRAW_INLINES:
			if (wv_box_is_inline_box(el) && wv_box_float(el) == WV_FLOAT_NONE && !wv_box_is_positioned(el))
			{
				wv_box_draw(el, list, pos.x, pos.y, clip);
				if (wv_box_display(el) == WV_DISPLAY_INLINE_BLOCK)
				{
					wv_box_draw_stacking_context(el, list, pos.x, pos.y, clip, false);
					descend = false;
				}
			}
			break;
		case WV_DRAW_ROOT: break;
		}

		if (!descend)
		{
			continue;
		}
		if (flag == WV_DRAW_POSITIONED)
		{
			if (!wv_box_is_positioned(el))
			{
				draw_children(el, list, pos.x, pos.y, clip, flag, zindex);
			}
		}
		else if (wv_box_float(el) == WV_FLOAT_NONE && wv_box_display(el) != WV_DISPLAY_INLINE_BLOCK &&
		         !wv_box_is_positioned(el))
		{
			draw_children(el, list, pos.x, pos.y, clip, flag, zindex);
		}
	}

	if (overflow_clips(b))
	{
		wv_list_del_clip(list);
	}
}

/* The distinct z-indexes of a box's positioned descendants, ascending, made in a. */
static int* positioned_zindexes(const wv_box* b, dd_arena* a, int* count)
{
	*count = 0;
	if (!b->positioned.len)
	{
		return NULL;
	}
	int* z = (int*)dd_arena_array(a, b->positioned.len, sizeof(int), sizeof(int));
	if (!z)
	{
		return NULL;
	}
	int n = 0;
	for (uint32_t i = 0; i < b->positioned.len; i++)
	{
		const int v = wv_box_zindex(b->positioned.p[i]);
		int at = 0;
		while (at < n && z[at] < v)
		{
			at++;
		}
		if (at < n && z[at] == v)
		{
			continue;
		}
		memmove(z + at + 1, z + at, (size_t)(n - at) * sizeof(int));
		z[at] = v;
		n++;
	}
	*count = n;
	return z;
}

void wv_box_draw_stacking_context(wv_box* b, wv_display_list* list, int x, int y, const wv_pos* clip,
                                  bool with_positioned)
{
	if (!wv_box_is_visible(b))
	{
		return;
	}
	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	int count = 0;
	const int* z = with_positioned ? positioned_zindexes(b, scratch, &count) : NULL;

	for (int i = 0; i < count; i++)
	{
		if (z[i] < 0)
		{
			draw_children(b, list, x, y, clip, WV_DRAW_POSITIONED, z[i]);
		}
	}

	draw_children(b, list, x, y, clip, WV_DRAW_BLOCK, 0);
	draw_children(b, list, x, y, clip, WV_DRAW_FLOATS, 0);
	draw_children(b, list, x, y, clip, WV_DRAW_INLINES, 0);

	for (int i = 0; i < count; i++)
	{
		if (z[i] == 0)
		{
			draw_children(b, list, x, y, clip, WV_DRAW_POSITIONED, z[i]);
		}
	}
	for (int i = 0; i < count; i++)
	{
		if (z[i] > 0)
		{
			draw_children(b, list, x, y, clip, WV_DRAW_POSITIONED, z[i]);
		}
	}
	dd_arena_restore(scratch, mark);
}

/* ---- Hit testing ------------------------------------------------------------------------------------------- */

bool wv_box_is_point_inside(const wv_box* b, int x, int y)
{
	const wv_style_display d = wv_box_display(b);
	if (d != WV_DISPLAY_INLINE && d != WV_DISPLAY_TABLE_ROW)
	{
		wv_pos pos = b->pos;
		wv_pos_add_margins(&pos, b->padding);
		wv_pos_add_margins(&pos, b->borders);
		return wv_pos_holds(pos, x, y);
	}

	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	wv_pos_vec boxes = {0};
	wv_box_get_inline_boxes(b, &boxes, scratch);
	bool inside = false;
	for (uint32_t i = 0; i < boxes.len && !inside; i++)
	{
		inside = wv_pos_holds(boxes.p[i], x, y);
	}
	dd_arena_restore(scratch, mark);
	return inside;
}

static wv_box* get_child_by_point(wv_box* b, int x, int y, int client_x, int client_y, wv_draw_flag flag, int zindex)
{
	wv_box* ret = NULL;

	if (overflow_clips(b) && !wv_pos_holds(b->pos, x, y))
	{
		return ret;
	}

	const int px = x - b->pos.x;
	const int py = y - b->pos.y;

	for (uint32_t n = b->children.len; n > 0 && !ret; n--)
	{
		wv_box* child = b->children.p[n - 1];
		if (!wv_box_is_visible(child) || wv_box_display(child) == WV_DISPLAY_INLINE_TEXT)
		{
			continue;
		}
		bool descend = true;
		switch (flag)
		{
		case WV_DRAW_POSITIONED:
			if (wv_box_is_positioned(child) && wv_box_zindex(child) == zindex)
			{
				if (wv_box_position(child, NULL) == WV_ELEMENT_POSITION_FIXED)
				{
					ret = wv_box_get_element_by_point(child, client_x, client_y, client_x, client_y);
					if (!ret && wv_box_is_point_inside(child, client_x, client_y))
					{
						ret = child;
					}
				}
				else
				{
					ret = wv_box_get_element_by_point(child, px, py, client_x, client_y);
					if (!ret && wv_box_is_point_inside(child, px, py))
					{
						ret = child;
					}
				}
				descend = false;
			}
			break;
		case WV_DRAW_BLOCK:
			if (!wv_box_is_inline_box(child) && wv_box_float(child) == WV_FLOAT_NONE && !wv_box_is_positioned(child) &&
			    wv_box_is_point_inside(child, px, py))
			{
				ret = child;
			}
			break;
		case WV_DRAW_FLOATS:
			if (wv_box_float(child) != WV_FLOAT_NONE && !wv_box_is_positioned(child))
			{
				ret = wv_box_get_element_by_point(child, px, py, client_x, client_y);
				if (!ret && wv_box_is_point_inside(child, px, py))
				{
					ret = child;
				}
				descend = false;
			}
			break;
		case WV_DRAW_INLINES:
			if (wv_box_is_inline_box(child) && wv_box_float(child) == WV_FLOAT_NONE && !wv_box_is_positioned(child))
			{
				if (wv_box_display(child) == WV_DISPLAY_INLINE_BLOCK)
				{
					ret = wv_box_get_element_by_point(child, px, py, client_x, client_y);
					descend = false;
				}
				if (!ret && wv_box_is_point_inside(child, px, py))
				{
					ret = child;
				}
			}
			break;
		case WV_DRAW_ROOT: break;
		}

		if (!descend || wv_box_is_positioned(child))
		{
			continue;
		}
		if (flag == WV_DRAW_POSITIONED)
		{
			wv_box* found = get_child_by_point(child, px, py, client_x, client_y, flag, zindex);
			if (found)
			{
				ret = found;
			}
		}
		else if (wv_box_float(child) == WV_FLOAT_NONE && wv_box_display(child) != WV_DISPLAY_INLINE_BLOCK)
		{
			wv_box* found = get_child_by_point(child, px, py, client_x, client_y, flag, zindex);
			if (found)
			{
				ret = found;
			}
		}
	}
	return ret;
}

wv_box* wv_box_get_element_by_point(wv_box* b, int x, int y, int client_x, int client_y)
{
	if (!wv_box_is_visible(b))
	{
		return NULL;
	}

	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	int count = 0;
	const int* z = positioned_zindexes(b, scratch, &count);
	wv_box* ret = NULL;

	for (int i = 0; i < count && !ret; i++)
	{
		if (z[i] > 0)
		{
			ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_POSITIONED, z[i]);
		}
	}
	for (int i = 0; i < count && !ret; i++)
	{
		if (z[i] == 0)
		{
			ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_POSITIONED, z[i]);
		}
	}
	if (!ret)
	{
		ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_INLINES, 0);
	}
	if (!ret)
	{
		ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_FLOATS, 0);
	}
	if (!ret)
	{
		ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_BLOCK, 0);
	}
	for (int i = 0; i < count && !ret; i++)
	{
		if (z[i] < 0)
		{
			ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_POSITIONED, z[i]);
		}
	}
	dd_arena_restore(scratch, mark);
	if (ret)
	{
		return ret;
	}

	if (b->css->position == WV_ELEMENT_POSITION_FIXED)
	{
		return wv_box_is_point_inside(b, client_x, client_y) ? b : NULL;
	}
	return wv_box_is_point_inside(b, x, y) ? b : NULL;
}
