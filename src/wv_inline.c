/* wv_inline.c - Inline layout: line boxes and where a line may break, inline boxes and their edges, baselines and
   vertical alignment. */

#include "wv_internal.h"

/* An inline box's left padding, border and margin go before its first word only. A word that does not open its
   parent does not open any ancestor either: `<a><i>two words</i></a>` gave every word the link's edges. */
int wv_box_get_inline_shift_left(const wv_box* b)
{
	int ret = 0;
	if (wv_box_display(b->parent) == WV_DISPLAY_INLINE)
	{
		const wv_style_display disp = wv_box_display(b);
		if (disp == WV_DISPLAY_INLINE_TEXT || disp == WV_DISPLAY_INLINE_BLOCK)
		{
			const wv_box* parent = b->parent;
			const wv_box* el = b;
			while (parent && wv_box_display(parent) == WV_DISPLAY_INLINE && wv_box_is_first_child_inline(parent, el))
			{
				ret += parent->padding.left + parent->borders.left + parent->margins.left;
				el = parent;
				parent = parent->parent;
			}
		}
	}
	return ret;
}

int wv_box_get_inline_shift_right(const wv_box* b)
{
	int ret = 0;
	if (wv_box_display(b->parent) == WV_DISPLAY_INLINE)
	{
		const wv_style_display disp = wv_box_display(b);
		if (disp == WV_DISPLAY_INLINE_TEXT || disp == WV_DISPLAY_INLINE_BLOCK)
		{
			const wv_box* parent = b->parent;
			const wv_box* el = b;
			while (parent && wv_box_display(parent) == WV_DISPLAY_INLINE && wv_box_is_last_child_inline(parent, el))
			{
				ret += parent->padding.right + parent->borders.right + parent->margins.right;
				el = parent;
				parent = parent->parent;
			}
		}
	}
	return ret;
}

int wv_box_get_base_line(const wv_box* b)
{
	if (wv_box_is_text(b))
	{
		return wv_box_get_base_line(b->parent);
	}
	if (b->type == WV_EL_FIELD)
	{
		return wv_field_base_line(b);
	}
	if (wv_box_is_replaced(b))
	{
		return 0;
	}
	return b->boxes.len ? wv_line_baseline(WV_BACK(&b->boxes)) + wv_box_cm_bottom(b) : 0;
}

void wv_box_get_inline_boxes(const wv_box* b, wv_pos_vec* boxes, dd_arena* a)
{
	if (b->css->display == WV_DISPLAY_TABLE_ROW)
	{
		for (uint32_t i = 0; i < b->children.len; i++)
		{
			const wv_box* el = b->children.p[i];
			if (wv_box_display(el) == WV_DISPLAY_TABLE_CELL)
			{
				wv_pos pos;
				pos.x = wv_box_left(el) + el->margins.left;
				pos.y = wv_box_top(el) - b->padding.top - b->borders.top;
				pos.width = wv_box_right(el) - pos.x - el->margins.right - el->margins.left;
				pos.height = wv_box_height(el) + b->padding.top + b->padding.bottom + b->borders.top +
				             b->borders.bottom;
				(void)WV_PUSH(a, boxes, pos);
			}
		}
		return;
	}

	const wv_line_box* old_box = NULL;
	wv_pos pos = {0, 0, 0, 0};
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const wv_box* el = b->children.p[i];
		if (el->skip)
		{
			continue;
		}
		if (el->box)
		{
			if (el->box != old_box)
			{
				if (old_box)
				{
					if (!boxes->len)
					{
						pos.x -= b->padding.left + b->borders.left;
						pos.width += b->padding.left + b->borders.left;
					}
					(void)WV_PUSH(a, boxes, pos);
				}
				old_box = el->box;
				pos.x = wv_box_left(el) + el->margins.left;
				pos.y = wv_box_top(el) - b->padding.top - b->borders.top;
				pos.width = 0;
				pos.height = 0;
			}
			pos.width = wv_box_right(el) - pos.x - el->margins.right - el->margins.left;
			pos.height = wv_max(pos.height, wv_box_height(el) + b->padding.top + b->padding.bottom + b->borders.top +
			                                    b->borders.bottom);
		}
		else if (wv_box_display(el) == WV_DISPLAY_INLINE)
		{
			wv_pos_vec sub_boxes = {0};
			wv_box_get_inline_boxes(el, &sub_boxes, a);
			if (sub_boxes.len)
			{
				WV_BACK(&sub_boxes).width += el->margins.right;
				if (!boxes->len && b->padding.left + b->borders.left > 0)
				{
					wv_pos padding_box = sub_boxes.p[0];
					padding_box.x -= b->padding.left + b->borders.left + el->margins.left;
					padding_box.width = b->padding.left + b->borders.left + el->margins.left;
					(void)WV_PUSH(a, boxes, padding_box);
				}
				WV_BACK(&sub_boxes).width += el->margins.right;
				for (uint32_t j = 0; j < sub_boxes.len; j++)
				{
					(void)WV_PUSH(a, boxes, sub_boxes.p[j]);
				}
			}
		}
	}
	if (pos.width || pos.height)
	{
		if (!boxes->len)
		{
			pos.x -= b->padding.left + b->borders.left;
			pos.width += b->padding.left + b->borders.left;
		}
		(void)WV_PUSH(a, boxes, pos);
	}
	if (boxes->len && b->padding.right + b->borders.right > 0)
	{
		wv_pos padding_box = WV_BACK(boxes);
		padding_box.x += padding_box.width;
		padding_box.width = b->padding.right + b->borders.right;
		(void)WV_PUSH(a, boxes, padding_box);
	}
}

int wv_box_render_inline(wv_box* b, wv_box* container, int max_width)
{
	if (wv_box_is_text(b))
	{
		return 0;
	}
	/* An inline box has no position of its own: its content sits in the container's line boxes, and painting
	   offsets that content by this. A box left from a layout as a block - before a late stylesheet made it
	   inline - stretched the page and shifted the text. */
	memset(&b->pos, 0, sizeof b->pos);

	int ret_width = 0;
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const int rw = wv_box_place_element(container, b->children.p[i], max_width);
		if (rw > ret_width)
		{
			ret_width = rw;
		}
	}
	return ret_width;
}

int wv_box_line_height(const wv_box* b)
{
	return b->type == WV_EL_IMAGE || b->type == WV_EL_FIELD ? wv_box_height(b) : b->css->line_height;
}

bool wv_box_is_first_child_inline(const wv_box* b, const wv_box* el)
{
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const wv_box* child = b->children.p[i];
		if (wv_box_is_white_space(child))
		{
			continue;
		}
		if (el == child)
		{
			return true;
		}
		if (wv_box_display(child) != WV_DISPLAY_INLINE || wv_box_have_inline_child(child))
		{
			return false;
		}
	}
	return false;
}

bool wv_box_is_last_child_inline(const wv_box* b, const wv_box* el)
{
	for (uint32_t i = b->children.len; i-- > 0;)
	{
		const wv_box* child = b->children.p[i];
		if (wv_box_is_white_space(child))
		{
			continue;
		}
		if (el == child)
		{
			return true;
		}
		if (wv_box_display(child) != WV_DISPLAY_INLINE || wv_box_have_inline_child(child))
		{
			return false;
		}
	}
	return false;
}

void wv_box_apply_vertical_align(wv_box* b)
{
	/* What it moved the lines by before, as a table aligns a cell it laid out earlier in the same way. */
	if (b->valign_shift)
	{
		for (uint32_t i = 0; i < b->boxes.len; i++)
		{
			wv_line_y_shift(b->boxes.p[i], -b->valign_shift);
		}
		b->valign_shift = 0;
	}
	if (!b->boxes.len)
	{
		return;
	}
	int add = 0;
	const int content_height = wv_line_bottom(WV_BACK(&b->boxes));
	if (b->pos.height > content_height)
	{
		switch (b->css->vertical_align)
		{
		case WV_VA_MIDDLE: add = (b->pos.height - content_height) / 2; break;
		case WV_VA_BOTTOM: add = b->pos.height - content_height; break;
		case WV_VA_BASELINE:
		case WV_VA_SUB:
		case WV_VA_SUPER:
		case WV_VA_TOP:
		case WV_VA_TEXT_TOP:
		case WV_VA_TEXT_BOTTOM: add = 0; break;
		}
	}
	if (add)
	{
		for (uint32_t i = 0; i < b->boxes.len; i++)
		{
			wv_line_y_shift(b->boxes.p[i], add);
		}
		b->valign_shift = add;
	}
}

bool wv_box_have_inline_child(const wv_box* b)
{
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		if (!wv_box_is_white_space(b->children.p[i]))
		{
			return true;
		}
	}
	return false;
}

/* ---- Line boxes -------------------------------------------------------------------------------------------- */

int wv_line_height(const wv_line_box* l)
{
	return l->type == WV_BOX_BLOCK ? wv_box_height(l->element) : l->height;
}

int wv_line_width(const wv_line_box* l)
{
	return l->type == WV_BOX_BLOCK ? wv_box_width(l->element) : l->width;
}

static wv_box* last_space(const wv_line_box* l)
{
	for (uint32_t i = l->items.len; i-- > 0;)
	{
		wv_box* el = l->items.p[i];
		if (wv_box_is_white_space(el) || wv_box_is_break(el))
		{
			return el;
		}
		break;
	}
	return NULL;
}

static bool is_break_only(const wv_line_box* l)
{
	if (!l->items.len)
	{
		return true;
	}
	if (!wv_box_is_break(l->items.p[0]))
	{
		return false;
	}
	for (uint32_t i = 1; i < l->items.len; i++)
	{
		if (!l->items.p[i]->skip)
		{
			return false;
		}
	}
	return true;
}

void wv_line_add_element(wv_line_box* l, wv_box* el)
{
	if (l->type == WV_BOX_BLOCK)
	{
		l->element = el;
		el->box = l;
		return;
	}
	el->skip = false;
	el->box = NULL;

	bool add = true;
	if ((!l->items.len && wv_box_is_white_space(el)) || wv_box_is_break(el))
	{
		el->skip = true;
	}
	else if (wv_box_is_white_space(el) && last_space(l))
	{
		add = false;
		el->skip = true;
	}

	if (add)
	{
		el->box = l;
		(void)WV_PUSH(l->arena, &l->items, el);
		if (!el->skip)
		{
			const int el_shift_left = wv_box_get_inline_shift_left(el);
			const int el_shift_right = wv_box_get_inline_shift_right(el);
			el->pos.x = l->box_left + l->width + el_shift_left + wv_box_cm_left(el);
			el->pos.y = l->box_top + wv_box_cm_top(el);
			l->width += wv_box_width(el) + el_shift_left + el_shift_right;
		}
	}
}

static int relative_height(const wv_box* el, const wv_length* offset)
{
	int h = 0;
	if (offset->units == WV_CSS_UNITS_PERCENTAGE && el->parent)
	{
		(void)wv_box_get_predefined_height(el->parent, &h);
	}
	return h;
}

static void finish_block(wv_line_box* l)
{
	wv_box* el = l->element;
	if (!el)
	{
		return;
	}
	wv_css_offsets offsets;
	if (wv_box_position(el, &offsets) != WV_ELEMENT_POSITION_RELATIVE)
	{
		return;
	}
	if (!wv_length_is_predefined(&offsets.left))
	{
		el->pos.x += wv_length_calc_percent(&offsets.left, l->box_right - l->box_left);
	}
	else if (!wv_length_is_predefined(&offsets.right))
	{
		el->pos.x -= wv_length_calc_percent(&offsets.right, l->box_right - l->box_left);
	}
	if (!wv_length_is_predefined(&offsets.top))
	{
		el->pos.y += wv_length_calc_percent(&offsets.top, relative_height(el, &offsets.top));
	}
	else if (!wv_length_is_predefined(&offsets.bottom))
	{
		el->pos.y -= wv_length_calc_percent(&offsets.bottom, relative_height(el, &offsets.bottom));
	}
}

static int first_pass_y(const wv_line_box* l, const wv_box* i, int base_line, int y1, int y2)
{
	const int h = l->height;
	switch (i->css->vertical_align)
	{
	case WV_VA_SUPER:
	case WV_VA_SUB:
	case WV_VA_BASELINE: return h - base_line - wv_box_height(i) + wv_box_get_base_line(i) + wv_box_cm_top(i);
	case WV_VA_TOP: return y1 + wv_box_cm_top(i);
	case WV_VA_TEXT_TOP: return h - base_line - l->font_metrics.ascent + wv_box_cm_top(i);
	case WV_VA_MIDDLE: return h - base_line - l->font_metrics.x_height / 2 - wv_box_height(i) / 2 + wv_box_cm_top(i);
	case WV_VA_BOTTOM: return y2 - wv_box_height(i) + wv_box_cm_top(i);
	case WV_VA_TEXT_BOTTOM: return h - base_line + l->font_metrics.descent - wv_box_height(i) + wv_box_cm_top(i);
	}
	return i->pos.y;
}

void wv_line_finish(wv_line_box* l, bool last_box)
{
	if (l->type == WV_BOX_BLOCK)
	{
		finish_block(l);
		return;
	}
	if (wv_line_is_empty(l) || (last_box && is_break_only(l)))
	{
		l->height = 0;
		return;
	}

	for (uint32_t n = l->items.len; n-- > 0;)
	{
		wv_box* i = l->items.p[n];
		if (!wv_box_is_white_space(i) && !wv_box_is_break(i))
		{
			break;
		}
		if (!i->skip)
		{
			i->skip = true;
			l->width -= wv_box_width(i);
		}
	}

	int base_line = l->font_metrics.descent;
	int line_height = l->line_height;

	int add_x = 0;
	const int room = l->box_right - l->box_left;
	switch (l->text_align)
	{
	case WV_TEXT_ALIGN_RIGHT: add_x = l->width < room ? room - l->width : 0; break;
	case WV_TEXT_ALIGN_CENTER: add_x = l->width < room ? (room - l->width) / 2 : 0; break;
	case WV_TEXT_ALIGN_LEFT:
	case WV_TEXT_ALIGN_JUSTIFY: add_x = 0; break;
	}

	l->height = 0;

	/* The line box's baseline and line height. */
	for (uint32_t n = 0; n < l->items.len; n++)
	{
		wv_box* i = l->items.p[n];
		if (wv_box_display(i) == WV_DISPLAY_INLINE_TEXT)
		{
			wv_font_metrics fm;
			(void)wv_box_get_font(i, &fm);
			base_line = wv_max(base_line, fm.descent);
			line_height = wv_max(line_height, wv_box_line_height(i));
			l->height = wv_max(l->height, fm.height);
		}
		i->pos.x += add_x;
	}

	if (l->height)
	{
		base_line += (line_height - l->height) / 2;
	}
	l->height = line_height;

	int y1 = 0;
	int y2 = l->height;

	for (uint32_t n = 0; n < l->items.len; n++)
	{
		wv_box* i = l->items.p[n];
		if (wv_box_display(i) == WV_DISPLAY_INLINE_TEXT)
		{
			wv_font_metrics fm;
			(void)wv_box_get_font(i, &fm);
			i->pos.y = l->height - base_line - fm.ascent;
		}
		else
		{
			i->pos.y = first_pass_y(l, i, base_line, y1, y2);
			y1 = wv_min(y1, wv_box_top(i));
			y2 = wv_max(y2, wv_box_bottom(i));
		}
	}

	for (uint32_t n = 0; n < l->items.len; n++)
	{
		wv_box* i = l->items.p[n];
		i->pos.y -= y1;
		i->pos.y += l->box_top;

		if (wv_box_display(i) != WV_DISPLAY_INLINE_TEXT)
		{
			if (i->css->vertical_align == WV_VA_TOP)
			{
				i->pos.y = l->box_top + wv_box_cm_top(i);
			}
			else if (i->css->vertical_align == WV_VA_BOTTOM)
			{
				i->pos.y = l->box_top + (y2 - y1) - wv_box_height(i) + wv_box_cm_top(i);
			}
		}

		/* Relatively positioned items move by their offsets: vertical percentages against the line's height. */
		wv_css_offsets offsets;
		if (wv_box_position(i, &offsets) == WV_ELEMENT_POSITION_RELATIVE)
		{
			if (!wv_length_is_predefined(&offsets.left))
			{
				i->pos.x += wv_length_calc_percent(&offsets.left, room);
			}
			else if (!wv_length_is_predefined(&offsets.right))
			{
				i->pos.x -= wv_length_calc_percent(&offsets.right, room);
			}
			if (!wv_length_is_predefined(&offsets.top))
			{
				i->pos.y += wv_length_calc_percent(&offsets.top, l->line_height);
			}
			else if (!wv_length_is_predefined(&offsets.bottom))
			{
				i->pos.y -= wv_length_calc_percent(&offsets.bottom, l->line_height);
			}
		}
	}
	l->height = y2 - y1;
	l->baseline = base_line - y1 - (l->height - line_height);
}

bool wv_line_can_hold(const wv_line_box* l, const wv_box* el, wv_white_space ws)
{
	if (l->type == WV_BOX_BLOCK)
	{
		return !(l->element || wv_box_is_inline_box(el));
	}
	if (!wv_box_is_inline_box(el) || wv_box_is_break(el))
	{
		return false;
	}
	if (ws == WV_WHITE_SPACE_NOWRAP || ws == WV_WHITE_SPACE_PRE)
	{
		return true;
	}
	return l->box_left + l->width + wv_box_width(el) + wv_box_get_inline_shift_left(el) +
	           wv_box_get_inline_shift_right(el) <=
	       l->box_right;
}

static uint32_t first_code_point(const char* s, size_t n)
{
	const unsigned char c = (unsigned char)s[0];
	const size_t length = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
	if (length == 1 || n < length)
	{
		return c;
	}
	uint32_t cp = (uint32_t)(c & (0x7F >> length));
	for (size_t i = 1; i < length; ++i)
	{
		cp = (cp << 6) | ((unsigned char)s[i] & 0x3Fu);
	}
	return cp;
}

static uint32_t last_code_point(const char* s, size_t n)
{
	size_t start = n - 1;
	while (start > 0 && ((unsigned char)s[start] & 0xC0) == 0x80)
	{
		--start;
	}
	return first_code_point(s + start, n - start);
}

static bool is_ideograph(uint32_t cp)
{
	return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
	       (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x3FFFF);
}

/* Whether a line may break between two words no space separates, as `<a>tubers</a>.` or `[3]` in three elements:
   only beside an ideograph, which the scanner splits its words at so lines can, or after a dash. */
static bool may_break_between(const wv_box* before, const wv_box* after)
{
	if (!before->text_len || !after->text_len)
	{
		return true;
	}
	const uint32_t last = last_code_point(before->text, before->text_len);
	return is_ideograph(last) || is_ideograph(first_code_point(after->text, after->text_len)) || last == '-' ||
	       (last >= 0x2010 && last <= 0x2014);
}

static bool wraps(wv_white_space ws)
{
	return ws == WV_WHITE_SPACE_NORMAL || ws == WV_WHITE_SPACE_PRE_WRAP || ws == WV_WHITE_SPACE_PRE_LINE;
}

/* A line breaks after a space whose white-space wraps, and between words only where may_break_between says. */
static bool glued(const wv_box* item, const wv_box* after)
{
	if (item->skip)
	{
		return false;
	}
	if (item->type == WV_EL_SPACE)
	{
		return !wraps(wv_box_white_space(item));
	}
	if (item->type != WV_EL_TEXT)
	{
		return false;
	}
	return after->type == WV_EL_SPACE || !may_break_between(item, after);
}

size_t wv_line_glued_tail(const wv_line_box* l, const wv_box* next)
{
	size_t count = 0;
	if (l->type != WV_BOX_LINE)
	{
		return count;
	}
	if (next->type != WV_EL_TEXT && (next->type != WV_EL_SPACE || wraps(wv_box_white_space(next))))
	{
		return count;
	}
	const wv_box* after = next;
	for (uint32_t i = l->items.len; i-- > 0 && glued(l->items.p[i], after);)
	{
		++count;
		after = l->items.p[i];
	}
	return count;
}

bool wv_line_holds_only(const wv_line_box* l, size_t count)
{
	for (size_t i = 0; i + count < l->items.len; i++)
	{
		if (!l->items.p[i]->skip)
		{
			return false;
		}
	}
	return true;
}

bool wv_line_take_tail(wv_line_box* l, size_t count, wv_box_vec* tail, dd_arena* a)
{
	if (!WV_RESERVE(a, tail, count))
	{
		return false;
	}
	const uint32_t first = l->items.len - (uint32_t)count;
	tail->len = 0;
	for (uint32_t i = first; i < l->items.len; i++)
	{
		wv_box* el = l->items.p[i];
		tail->p[tail->len++] = el;
		l->width -= wv_box_width(el) + wv_box_get_inline_shift_left(el) + wv_box_get_inline_shift_right(el);
		el->box = NULL;
	}
	l->items.len = first;
	return true;
}

bool wv_line_is_empty(const wv_line_box* l)
{
	if (l->type == WV_BOX_BLOCK)
	{
		return l->element == NULL;
	}
	for (uint32_t i = l->items.len; i-- > 0;)
	{
		if (!l->items.p[i]->skip || wv_box_is_break(l->items.p[i]))
		{
			return false;
		}
	}
	return true;
}

int wv_line_baseline(const wv_line_box* l)
{
	if (l->type == WV_BOX_BLOCK)
	{
		return l->element ? wv_box_get_base_line(l->element) : 0;
	}
	return l->baseline;
}

void wv_line_get_elements(const wv_line_box* l, wv_box_vec* els, dd_arena* a)
{
	if (l->type == WV_BOX_BLOCK)
	{
		(void)WV_PUSH(a, els, l->element);
		return;
	}
	for (uint32_t i = 0; i < l->items.len; i++)
	{
		(void)WV_INSERT(a, els, i, l->items.p[i]);
	}
}

static bool collapsible(const wv_box* el, int margin)
{
	return el && wv_box_in_normal_flow(el) && wv_box_float(el) == WV_FLOAT_NONE && margin >= 0 && el->parent;
}

int wv_line_top_margin(const wv_line_box* l)
{
	if (l->type == WV_BOX_BLOCK && collapsible(l->element, l->element ? l->element->margins.top : 0))
	{
		return l->element->margins.top;
	}
	return 0;
}

int wv_line_bottom_margin(const wv_line_box* l)
{
	if (l->type == WV_BOX_BLOCK && collapsible(l->element, l->element ? l->element->margins.bottom : 0))
	{
		return l->element->margins.bottom;
	}
	return 0;
}

void wv_line_y_shift(wv_line_box* l, int shift)
{
	l->box_top += shift;
	if (l->type == WV_BOX_BLOCK)
	{
		if (l->element)
		{
			l->element->pos.y += shift;
		}
		return;
	}
	for (uint32_t i = 0; i < l->items.len; i++)
	{
		l->items.p[i]->pos.y += shift;
	}
}

void wv_line_new_width(wv_line_box* l, int left, int right, wv_box_vec* els, dd_arena* a)
{
	if (l->type == WV_BOX_BLOCK)
	{
		return;
	}
	const int add = left - l->box_left;
	if (!add)
	{
		return;
	}
	l->box_left = left;
	l->box_right = right;
	l->width = 0;
	uint32_t remove_begin = l->items.len;
	for (uint32_t i = 1; i < l->items.len; i++)
	{
		wv_box* el = l->items.p[i];
		if (el->skip)
		{
			continue;
		}
		const int w = wv_box_width(el) + wv_box_get_inline_shift_right(el) + wv_box_get_inline_shift_left(el);
		if (l->box_left + l->width + w > l->box_right)
		{
			remove_begin = i;
			break;
		}
		el->pos.x += add;
		l->width += w;
	}
	if (remove_begin != l->items.len)
	{
		for (uint32_t i = remove_begin; i < l->items.len; i++)
		{
			(void)WV_INSERT(a, els, i - remove_begin, l->items.p[i]);
		}
		l->items.len = remove_begin;
		for (uint32_t i = 0; i < els->len; i++)
		{
			els->p[i]->box = NULL;
		}
	}
}
