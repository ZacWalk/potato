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
	l->clip_depth++;
}

void wv_list_set_clip_base(wv_display_list* l, int depth)
{
	const wv_pos none = {0, 0, 0, 0};
	push_item(l, none, WV_ITEM_CLIP_BASE, false, false, (uint32_t)depth);
	l->clip_depth++;
}

void wv_list_del_clip(wv_display_list* l)
{
	const wv_pos none = {0, 0, 0, 0};
	push_item(l, none, WV_ITEM_UNCLIP, false, false, 0);
	l->clip_depth--;
}

void wv_list_clear(wv_display_list* l)
{
	l->items.len = 0;
	l->texts.len = 0;
	l->backgrounds.len = 0;
	l->borders.len = 0;
	l->markers.len = 0;
	l->fixed = 0;
	l->clip_depth = 0;
	l->absolute_clips = 0;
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

		if (item->type == WV_ITEM_CLIP || item->type == WV_ITEM_CLIP_BASE)
		{
			if (item->type == WV_ITEM_CLIP)
			{
				wv_renderer_set_clip(r, pos, item->valid_x, item->valid_y);
			}
			else
			{
				wv_renderer_set_clip_base(r, item->index);
			}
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
			bg.gradient_box = moved(bg.gradient_box, dx, dy);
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
		case WV_ITEM_CLIP_BASE:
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

/* Whether a box clips what is in it. The root's overflow, or the body's when the root has none, is the window's. */
static bool overflow_clips(const wv_box* b)
{
	if (b->css->overflow <= WV_OVERFLOW_VISIBLE || !b->parent || b->css->display == WV_DISPLAY_TABLE)
	{
		return false;
	}
	return !wv_box_is_body(b) || b->parent->css->overflow > WV_OVERFLOW_VISIBLE;
}

const wv_background* wv_box_get_background(const wv_box* b, bool own_only)
{
	const wv_background* bg = &b->css->bg;
	const bool empty = (!bg->image || !bg->image[0]) && !bg->gradient && !bg->color.alpha;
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

/* A layer's first tile, by background-size and background-position: an image of the natural size given, or nothing.
   A side left auto keeps the image's proportions, where it has any. */
static wv_pos first_tile(const wv_background* bg, wv_size natural, bool proportioned, wv_pos origin)
{
	if (!natural.width || !natural.height)
	{
		const wv_pos nothing = {origin.x, origin.y, 0, 0};
		return nothing;
	}
	wv_size img_new_sz = natural;
	const double img_ar_width = (double)natural.width / (double)natural.height;
	const double img_ar_height = (double)natural.height / (double)natural.width;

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
				img_new_sz.width = proportioned ? wv_px_d((double)img_new_sz.height * img_ar_width) : natural.width;
			}
			break;
		}
	}
	else
	{
		img_new_sz.width = wv_length_size(&bg->position.width, origin.width);
		if (wv_length_is_predefined(&bg->position.height))
		{
			img_new_sz.height = proportioned ? wv_px_d((double)img_new_sz.width * img_ar_height) : natural.height;
		}
		else
		{
			img_new_sz.height = wv_length_size(&bg->position.height, origin.height);
		}
	}

	const wv_pos tile = {origin.x + wv_length_calc_percent(&bg->position.x, origin.width - img_new_sz.width),
	                     origin.y + wv_length_calc_percent(&bg->position.y, origin.height - img_new_sz.height),
	                     img_new_sz.width, img_new_sz.height};
	return tile;
}

static void init_background_paint(const wv_box* b, wv_pos pos, wv_background_paint* bg_paint, const wv_background* bg)
{
	if (!bg)
	{
		return;
	}

	bg_paint->color = bg->color;
	/* A masked background is its mask in its colour, and nothing until the mask is there. */
	if (b->css->mask && bg == &b->css->bg)
	{
		bg_paint->masked = true;
		bg = b->css->mask;
	}
	bg_paint->attachment = bg->attachment;
	/* A stand-in for a picture the host cannot draw is no background. */
	const wv_image* image = wv_doc_find_image(b->doc, bg->image, bg->baseurl);
	if (image && !image_stand_in(image))
	{
		bg_paint->image = image;
	}
	bg_paint->repeat = bg->repeat;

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
	case WV_BACKGROUND_BOX_TEXT: break;
	}

	switch (bg->origin)
	{
	case WV_BACKGROUND_BOX_BORDER: bg_paint->origin_box = border_box; break;
	case WV_BACKGROUND_BOX_CONTENT: bg_paint->origin_box = content_box; break;
	case WV_BACKGROUND_BOX_PADDING:
	case WV_BACKGROUND_BOX_TEXT: bg_paint->origin_box = padding_box; break;
	}

	if (bg_paint->image)
	{
		const wv_pos tile = first_tile(bg, wv_image_size(bg_paint->image), true, bg_paint->origin_box);
		bg_paint->image_size.width = tile.width;
		bg_paint->image_size.height = tile.height;
		bg_paint->position_x = tile.x;
		bg_paint->position_y = tile.y;
	}
	bg_paint->gradient = bg->gradient;
	if (bg->gradient)
	{
		/* Placed as the picture is where it is the only layer; beside one, over the whole box. */
		const wv_pos origin = bg_paint->origin_box;
		const wv_size whole = {origin.width, origin.height};
		bg_paint->gradient_box = wv_empty_s(bg->image) ? first_tile(bg, whole, false, origin) : origin;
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

/* The size of a picture in a box, by its object-fit. */
static wv_size fitted_size(const wv_box* b, wv_size natural, wv_pos box)
{
	wv_size size = {box.width, box.height};
	const wv_object_fit fit = b->css->object_fit;
	if (fit == WV_OBJECT_FIT_FILL || natural.width <= 0 || natural.height <= 0)
	{
		return size;
	}
	const double across = (double)box.width / natural.width;
	const double down = (double)box.height / natural.height;
	double scale = 1.0;
	switch (fit)
	{
	case WV_OBJECT_FIT_CONTAIN: scale = across < down ? across : down; break;
	case WV_OBJECT_FIT_COVER: scale = across > down ? across : down; break;
	case WV_OBJECT_FIT_SCALE_DOWN:
		scale = across < down ? across : down;
		scale = scale < 1.0 ? scale : 1.0;
		break;
	case WV_OBJECT_FIT_FILL:
	case WV_OBJECT_FIT_NONE: break;
	}
	size.width = wv_px_d((double)natural.width * scale);
	size.height = wv_px_d((double)natural.height * scale);
	return size;
}

static void draw_picture(wv_box* b, wv_display_list* list, wv_pos pos)
{
	wv_background_paint bg;
	memset(&bg, 0, sizeof bg);
	const bool drawing = b->type == WV_EL_SVG;
	if (drawing && !b->element)
	{
		return;
	}
	bg.image = wv_doc_find_image(b->doc, drawing ? wv_el_svg_url(b->element) : wv_box_image_src(b), NULL);
	if (!bg.image || (drawing && image_stand_in(bg.image)))
	{
		return;
	}
	bg.clip_box = pos;
	bg.origin_box = pos;
	bg.border_box = pos;
	wv_pos_add_margins(&bg.border_box, b->padding);
	wv_pos_add_margins(&bg.border_box, b->borders);
	bg.repeat = WV_BACKGROUND_REPEAT_NO_REPEAT;
	bg.image_size = fitted_size(b, wv_image_size(bg.image), pos);
	bg.border_radius = b->css->borders.radius;
	bg.position_x = pos.x + (pos.width - bg.image_size.width) / 2;
	bg.position_y = pos.y + (pos.height - bg.image_size.height) / 2;
	wv_list_draw_background(list, &bg);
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
	else if (b->type == WV_EL_FIELD && b->css->see_through)
	{
		/* The tick box behind a label a page styles as a button or a menu. */
	}
	else if (wv_box_is_replaced(b))
	{
		draw_background(b, list, x, y, clip);

		if (wv_pos_touches(pos, clip))
		{
			if (b->type == WV_EL_FIELD)
			{
				wv_field_draw(b, list, pos);
			}
			else
			{
				draw_picture(b, list, pos);
			}
		}
	}
	else
	{
		draw_background(b, list, x, y, clip);

		if (b->element && !b->children.len && wv_eq(wv_box_tag(b), "textarea"))
		{
			wv_field_draw(b, list, pos);
		}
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
				/* A box is clipped by its containing block and what holds that, not by all it is written in. */
				const wv_element_position position = wv_box_position(el, NULL);
				const int clips = position == WV_ELEMENT_POSITION_FIXED      ? 0
				                  : position == WV_ELEMENT_POSITION_ABSOLUTE ? list->absolute_clips
				                                                             : list->clip_depth;
				const bool escapes = clips < list->clip_depth;
				if (escapes)
				{
					wv_list_set_clip_base(list, clips);
				}
				if (position == WV_ELEMENT_POSITION_FIXED)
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
				if (escapes)
				{
					wv_list_del_clip(list);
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
	const int absolute_clips = list->absolute_clips;
	if (with_positioned)
	{
		list->absolute_clips = list->clip_depth + (overflow_clips(b) ? 1 : 0);
	}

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
	list->absolute_clips = absolute_clips;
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

/* Which boxes can be hit at a point: outside a box that clips, only those positioned against what holds it. */
typedef enum reach
{
	REACH_ALL,
	REACH_ABSOLUTE, /* And fixed. */
	REACH_FIXED,
} reach;

static wv_box* element_by_point(wv_box* b, int x, int y, int client_x, int client_y, reach within);

static wv_box* get_child_by_point(wv_box* b, int x, int y, int client_x, int client_y, wv_draw_flag flag, int zindex,
                                  reach within)
{
	wv_box* ret = NULL;

	if (overflow_clips(b) && !wv_pos_holds(b->pos, x, y))
	{
		if (flag != WV_DRAW_POSITIONED)
		{
			return ret;
		}
		if (wv_box_is_positioned(b))
		{
			within = REACH_FIXED;
		}
		else if (within == REACH_ALL)
		{
			within = REACH_ABSOLUTE;
		}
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
				const wv_element_position position = wv_box_position(child, NULL);
				if (position == WV_ELEMENT_POSITION_FIXED)
				{
					ret = element_by_point(child, client_x, client_y, client_x, client_y, REACH_ALL);
					if (!ret && wv_box_is_point_inside(child, client_x, client_y))
					{
						ret = child;
					}
				}
				else
				{
					const bool open = within == REACH_ALL ||
					                  (within == REACH_ABSOLUTE && position == WV_ELEMENT_POSITION_ABSOLUTE);
					ret = element_by_point(child, px, py, client_x, client_y, open ? REACH_ALL : REACH_FIXED);
					if (!ret && open && wv_box_is_point_inside(child, px, py))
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
			wv_box* found = get_child_by_point(child, px, py, client_x, client_y, flag, zindex, within);
			if (found)
			{
				ret = found;
			}
		}
		else if (wv_box_float(child) == WV_FLOAT_NONE && wv_box_display(child) != WV_DISPLAY_INLINE_BLOCK)
		{
			wv_box* found = get_child_by_point(child, px, py, client_x, client_y, flag, zindex, within);
			if (found)
			{
				ret = found;
			}
		}
	}
	return ret;
}

static wv_box* element_by_point(wv_box* b, int x, int y, int client_x, int client_y, reach within)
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
			ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_POSITIONED, z[i], within);
		}
	}
	for (int i = 0; i < count && !ret; i++)
	{
		if (z[i] == 0)
		{
			ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_POSITIONED, z[i], within);
		}
	}
	const bool open = within == REACH_ALL;
	if (!ret && open)
	{
		ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_INLINES, 0, within);
	}
	if (!ret && open)
	{
		ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_FLOATS, 0, within);
	}
	if (!ret && open)
	{
		ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_BLOCK, 0, within);
	}
	for (int i = 0; i < count && !ret; i++)
	{
		if (z[i] < 0)
		{
			ret = get_child_by_point(b, x, y, client_x, client_y, WV_DRAW_POSITIONED, z[i], within);
		}
	}
	dd_arena_restore(scratch, mark);
	if (ret || !open)
	{
		return ret;
	}

	if (b->css->position == WV_ELEMENT_POSITION_FIXED)
	{
		return wv_box_is_point_inside(b, client_x, client_y) ? b : NULL;
	}
	return wv_box_is_point_inside(b, x, y) ? b : NULL;
}

wv_box* wv_box_get_element_by_point(wv_box* b, int x, int y, int client_x, int client_y)
{
	return element_by_point(b, x, y, client_x, client_y, REACH_ALL);
}
