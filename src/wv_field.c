/* wv_field.c - Form controls drawn as a page shows them before anyone uses it: their sizes without CSS, their labels,
   values and hints, and the marks of boxes that are ticked. Nothing can be typed in one. */

#include "wv_internal.h"

typedef enum field_kind
{
	FIELD_TEXT,
	FIELD_BUTTON,
	FIELD_CHECK,
	FIELD_RANGE,
	FIELD_SELECT,
	FIELD_AREA,
	FIELD_BLANK,
} field_kind;

static field_kind kind_of(const wv_element* el)
{
	if (wv_eq(el->tag, "select"))
	{
		return FIELD_SELECT;
	}
	if (wv_eq(el->tag, "textarea"))
	{
		return FIELD_AREA;
	}
	static const struct
	{
		const char* type;
		field_kind kind;
	} kinds[] = {
		{"submit", FIELD_BUTTON}, {"reset", FIELD_BUTTON}, {"button", FIELD_BUTTON},
		{"image", FIELD_BUTTON},  {"file", FIELD_BUTTON},  {"checkbox", FIELD_CHECK},
		{"radio", FIELD_CHECK},   {"range", FIELD_RANGE},  {"color", FIELD_BLANK},
	};
	const char* type = wv_el_get_attr(el, "type", wv_empty);
	for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++)
	{
		if (wv_ieq(type, kinds[i].type))
		{
			return kinds[i].kind;
		}
	}
	return FIELD_TEXT;
}

static bool has(const wv_element* el, const char* name)
{
	return wv_el_get_attr(el, name, NULL) != NULL;
}

/* The option a list shows, or for `widest` the width of its longest. */
static const wv_element* shown_option(const wv_element* el, const wv_element* found, const wv_box* b, dd_arena* a,
                                      int* widest)
{
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		const wv_element* child = el->children.p[i];
		if (wv_eq(child->tag, "optgroup"))
		{
			for (uint32_t j = 0; j < child->children.len; j++)
			{
				const wv_element* option = child->children.p[j];
				if (wv_eq(option->tag, "option"))
				{
					found = !found || has(option, "selected") ? option : found;
					const char* text = wv_trim(a, wv_el_get_text(option, a));
					*widest = wv_max(*widest, wv_doc_text_width(b->doc, text, strlen(text), b->css->font));
				}
			}
		}
		else if (wv_eq(child->tag, "option"))
		{
			found = !found || has(child, "selected") ? child : found;
			const char* text = wv_trim(a, wv_el_get_text(child, a));
			*widest = wv_max(*widest, wv_doc_text_width(b->doc, text, strlen(text), b->css->font));
		}
	}
	return found;
}

static const char* label_of(const wv_box* b, field_kind kind, dd_arena* a, bool* hint, int* widest)
{
	const wv_element* el = b->element;
	*hint = false;
	if (kind == FIELD_SELECT)
	{
		const wv_element* option = shown_option(el, NULL, b, a, widest);
		return option ? wv_trim(a, wv_el_get_text(option, a)) : wv_empty;
	}
	const char* type = wv_el_get_attr(el, "type", wv_empty);
	if (kind == FIELD_BUTTON)
	{
		return wv_ieq(type, "image")  ? wv_el_get_attr(el, "alt", wv_empty)
		       : wv_ieq(type, "file") ? "Choose file"
		                              : wv_el_get_attr(el, "value",
		                                               wv_ieq(type, "reset")    ? "Reset"
		                                               : wv_ieq(type, "submit") ? "Submit"
		                                                                        : wv_empty);
	}
	if (kind == FIELD_TEXT || kind == FIELD_AREA)
	{
		const char* value = kind == FIELD_AREA || wv_ieq(type, "password") ? wv_empty
		                                                                   : wv_el_get_attr(el, "value", wv_empty);
		*hint = !value[0];
		return *hint ? wv_el_get_attr(el, "placeholder", wv_empty) : value;
	}
	return wv_empty;
}

enum
{
	ARROW_WIDTH = 16,
	CHECK_SIDE = 11
};

static int text_width(const wv_box* b, const char* text)
{
	return wv_doc_text_width(b->doc, text, strlen(text), b->css->font);
}

wv_size wv_field_natural_size(const wv_box* b)
{
	const field_kind kind = kind_of(b->element);
	wv_size size = {0, b->css->line_height};
	bool hint = false;
	int widest = 0;
	const dd_arena_mark mark = dd_arena_save(&b->doc->scratch);
	switch (kind)
	{
	case FIELD_CHECK:
		size.width = CHECK_SIDE;
		size.height = CHECK_SIDE;
		break;
	case FIELD_RANGE:
		size.width = 129;
		size.height = 16;
		break;
	case FIELD_BLANK: size.width = 40; break;
	case FIELD_BUTTON: size.width = text_width(b, label_of(b, kind, &b->doc->scratch, &hint, &widest)); break;
	case FIELD_SELECT:
		(void)label_of(b, kind, &b->doc->scratch, &hint, &widest);
		size.width = wv_px_add(widest, ARROW_WIDTH);
		break;
	case FIELD_TEXT:
	case FIELD_AREA:
	{
		const int columns = wv_clamp(wv_stoi(wv_box_attr(b, "size", wv_empty), 20), 1, 1000);
		size.width = columns * text_width(b, "0");
		break;
	}
	}
	dd_arena_restore(&b->doc->scratch, mark);
	return size;
}

int wv_field_base_line(const wv_box* b)
{
	if (kind_of(b->element) == FIELD_CHECK)
	{
		return 0;
	}
	const wv_font_metrics* fm = &b->css->font_metrics;
	return wv_box_cm_bottom(b) + (b->pos.height - fm->height) / 2 + fm->descent;
}

static void draw_block(wv_display_list* list, wv_pos pos, wv_color color, int radius)
{
	wv_background_paint bg;
	memset(&bg, 0, sizeof bg);
	bg.color = color;
	bg.clip_box = pos;
	bg.origin_box = pos;
	bg.border_box = pos;
	wv_length* radii[] = {&bg.border_radius.top_left_x,     &bg.border_radius.top_left_y,
	                      &bg.border_radius.top_right_x,    &bg.border_radius.top_right_y,
	                      &bg.border_radius.bottom_right_x, &bg.border_radius.bottom_right_y,
	                      &bg.border_radius.bottom_left_x,  &bg.border_radius.bottom_left_y};
	for (size_t i = 0; i < sizeof radii / sizeof radii[0]; i++)
	{
		wv_length_set(radii[i], (float)radius, WV_CSS_UNITS_PX);
	}
	wv_list_draw_background(list, &bg);
}

static void draw_label(const wv_box* b, wv_display_list* list, wv_pos pos, const char* text, bool hint)
{
	const wv_computed* cs = b->css;
	wv_color color = cs->inherited.color;
	if (hint)
	{
		color.alpha = (uint8_t)(color.alpha * 5 / 8);
	}
	const int height = cs->font_metrics.height;
	const int width = text_width(b, text);
	wv_pos at = {pos.x, pos.y + (pos.height - height) / 2, width, height};
	if (kind_of(b->element) == FIELD_AREA)
	{
		at.y = pos.y;
	}
	else if (width < pos.width && cs->inherited.text_align == WV_TEXT_ALIGN_CENTER)
	{
		at.x += (pos.width - width) / 2;
	}
	else if (width < pos.width && cs->inherited.text_align == WV_TEXT_ALIGN_RIGHT)
	{
		at.x += pos.width - width;
	}
	wv_list_draw_text(list, text, strlen(text), cs->font, color, at);
}

void wv_field_draw(const wv_box* b, wv_display_list* list, wv_pos pos)
{
	static const wv_color accent = {.red = 0x00, .green = 0x75, .blue = 0xff, .alpha = 0xff};
	static const wv_color groove = {.red = 0xb2, .green = 0xb2, .blue = 0xb2, .alpha = 0xff};
	const field_kind kind = kind_of(b->element);
	if (kind == FIELD_CHECK)
	{
		if (has(b->element, "checked") && pos.width > 4 && pos.height > 4)
		{
			const bool round = wv_ieq(wv_box_attr(b, "type", wv_empty), "radio");
			const wv_pos dot = {pos.x + 2, pos.y + 2, pos.width - 4, pos.height - 4};
			draw_block(list, dot, accent, round ? dot.width : 1);
		}
		return;
	}
	if (kind == FIELD_RANGE)
	{
		const wv_pos track = {pos.x, pos.y + (pos.height - 4) / 2, pos.width, 4};
		const wv_pos thumb = {pos.x + (pos.width - 14) / 2, pos.y + (pos.height - 14) / 2, 14, 14};
		draw_block(list, track, groove, 2);
		draw_block(list, thumb, accent, 7);
		return;
	}
	bool hint = false;
	int widest = 0;
	const char* text = label_of(b, kind, list->arena, &hint, &widest);
	wv_list_set_clip(list, pos, true, true);
	/* One styled with its own arrow has it as a background. */
	const bool arrow = kind == FIELD_SELECT && wv_empty_s(b->css->bg.image);
	if (text[0])
	{
		wv_pos room = pos;
		room.width -= arrow ? ARROW_WIDTH : 0;
		draw_label(b, list, room, text, hint);
	}
	if (arrow)
	{
		for (int row = 0; row < 4; row++)
		{
			const wv_pos line = {pos.x + pos.width - 11 + row, pos.y + (pos.height - 4) / 2 + row, 7 - 2 * row, 1};
			draw_block(list, line, b->css->inherited.color, 0);
		}
	}
	wv_list_del_clip(list);
}
