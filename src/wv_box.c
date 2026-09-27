/* wv_box.c - The box tree: building it from the styled DOM (anonymous boxes, display: contents, list markers,
   table fix-up and caption wrappers, text runs) and the accessors every formatting context shares. The tree lives
   in doc->boxes, given back when the tree is built again. */

#include "wv_internal.h"

wv_box* wv_box_make(wv_document* doc, wv_element* el, wv_element_type type, const wv_computed* css)
{
	wv_box* b = (wv_box*)dd_arena_alloc(&doc->boxes, sizeof *b, 8);
	if (b == NULL)
	{
		return NULL;
	}
	b->type = type;
	b->doc = doc;
	b->element = el;
	b->css = css ? css : wv_computed_initial();
	b->text = wv_empty;
	b->transformed_text = wv_empty;
	b->text_transform = WV_TEXT_TRANSFORM_NONE;
	b->draw_spaces = true;
	return b;
}

static void build_children(wv_box* b, wv_element* el);

wv_box* wv_box_build(wv_element* root)
{
	wv_box* b = wv_box_make(root->doc, root, root->type, root->css);
	if (b == NULL)
	{
		return NULL;
	}
	root->layout = b;
	build_children(b, root);
	return b;
}

/* Forgets the boxes of a subtree that generates none. */
static void forget_boxes(wv_element* el)
{
	el->layout = NULL;
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		forget_boxes(el->children.p[i]);
	}
}

/* The used edges from the computed ones, until layout resolves their percentages. */
static void init_edges(wv_box* b)
{
	const wv_computed* cs = b->css;
	b->margins.left = wv_length_calc_percent(&cs->margins.left, 0);
	b->margins.right = wv_length_calc_percent(&cs->margins.right, 0);
	b->margins.top = wv_length_calc_percent(&cs->margins.top, 0);
	b->margins.bottom = wv_length_calc_percent(&cs->margins.bottom, 0);
	b->padding.left = wv_length_calc_percent(&cs->padding.left, 0);
	b->padding.right = wv_length_calc_percent(&cs->padding.right, 0);
	b->padding.top = wv_length_calc_percent(&cs->padding.top, 0);
	b->padding.bottom = wv_length_calc_percent(&cs->padding.bottom, 0);
	b->borders.left = wv_length_size(&cs->borders.left.width, 0);
	b->borders.right = wv_length_size(&cs->borders.right.width, 0);
	b->borders.top = wv_length_size(&cs->borders.top.width, 0);
	b->borders.bottom = wv_length_size(&cs->borders.bottom.width, 0);
}

static wv_box* make_anonymous(wv_box* b, wv_style_display display, wv_element_type type)
{
	wv_box* box = wv_box_make(b->doc, NULL, type, wv_anonymous_style(b->doc, b->css, display));
	if (box)
	{
		box->parent = b;
	}
	return box;
}

static void add_child(wv_box* parent, wv_box* child)
{
	if (child && WV_PUSH(&parent->doc->boxes, &parent->children, child))
	{
		child->parent = parent;
	}
}

static bool is_row_group(wv_style_display d)
{
	return d == WV_DISPLAY_TABLE_ROW_GROUP || d == WV_DISPLAY_TABLE_HEADER_GROUP || d == WV_DISPLAY_TABLE_FOOTER_GROUP;
}

/* What a table holds directly: row groups, rows, captions and columns. */
static bool is_proper_table_child(wv_style_display d)
{
	return is_row_group(d) || d == WV_DISPLAY_TABLE_ROW || d == WV_DISPLAY_TABLE_CAPTION ||
	       d == WV_DISPLAY_TABLE_COLUMN || d == WV_DISPLAY_TABLE_COLUMN_GROUP;
}

static bool fits_table_part(wv_style_display display, wv_style_display d)
{
	if (display == WV_DISPLAY_TABLE)
	{
		return is_proper_table_child(d);
	}
	return is_row_group(display) ? d == WV_DISPLAY_TABLE_ROW : d == WV_DISPLAY_TABLE_CELL;
}

static bool is_table_part(const wv_box* child)
{
	const wv_style_display d = wv_box_display(child);
	return is_proper_table_child(d) || d == WV_DISPLAY_TABLE_CELL;
}

static wv_box* wrap_captions(wv_box* b, wv_box* table);

/* Gives table parts the anonymous rows, cells and tables CSS 2.1 17.2.1 says they lack. */
static void fix_table_children(wv_box* b)
{
	const wv_style_display display = b->css->display;

	if (display == WV_DISPLAY_TABLE || is_row_group(display) || display == WV_DISPLAY_TABLE_ROW)
	{
		/* A table holds row groups, rows and captions, a row group rows, and a row cells: any other run of
		   children goes in an anonymous row, or cell, and spaces between them are dropped. */
		uint32_t kept = 0;
		bool all_fit = true;
		for (uint32_t i = 0; i < b->children.len; i++)
		{
			wv_box* child = b->children.p[i];
			if (child->type == WV_EL_SPACE)
			{
				continue;
			}
			b->children.p[kept++] = child;
			all_fit = all_fit && fits_table_part(display, wv_box_display(child));
		}
		b->children.len = kept;
		if (all_fit)
		{
			return;
		}

		wv_box_vec children = b->children;
		memset(&b->children, 0, sizeof b->children);
		wv_box* run = NULL;
		for (uint32_t i = 0; i < children.len; i++)
		{
			wv_box* child = children.p[i];
			if (fits_table_part(display, wv_box_display(child)))
			{
				run = NULL;
				add_child(b, child);
				continue;
			}
			if (!run)
			{
				const wv_style_display anonymous = display == WV_DISPLAY_TABLE_ROW ? WV_DISPLAY_TABLE_CELL
				                                                                   : WV_DISPLAY_TABLE_ROW;
				run = make_anonymous(b, anonymous, WV_EL_ANONYMOUS);
				if (!run)
				{
					continue;
				}
				add_child(b, run);
			}
			add_child(run, child);
		}
		for (uint32_t i = 0; i < b->children.len; i++)
		{
			if (b->children.p[i]->type == WV_EL_ANONYMOUS)
			{
				fix_table_children(b->children.p[i]);
			}
		}
		return;
	}

	/* Elsewhere a run of cells goes in an anonymous row, and a run of rows, row groups and captions in an
	   anonymous table; the spaces between them are dropped. */
	bool any = false;
	for (uint32_t i = 0; i < b->children.len && !any; i++)
	{
		any = is_table_part(b->children.p[i]);
	}
	if (!any)
	{
		return;
	}

	wv_box_vec children = b->children;
	memset(&b->children, 0, sizeof b->children);
	wv_box* table = NULL;
	wv_box* row = NULL;
	for (uint32_t i = 0; i < children.len; i++)
	{
		wv_box* child = children.p[i];
		if (table && child->type == WV_EL_SPACE)
		{
			/* A space between two table parts is dropped; one that ends the run is not. */
			uint32_t next = i + 1;
			while (next < children.len && children.p[next]->type == WV_EL_SPACE)
			{
				++next;
			}
			if (next < children.len && is_table_part(children.p[next]))
			{
				continue;
			}
		}
		if (!is_table_part(child))
		{
			table = NULL;
			row = NULL;
			add_child(b, child);
			continue;
		}
		if (!table)
		{
			table = make_anonymous(b, WV_DISPLAY_TABLE, WV_EL_ANONYMOUS);
			if (!table)
			{
				continue;
			}
			add_child(b, table);
		}
		if (wv_box_display(child) == WV_DISPLAY_TABLE_CELL)
		{
			if (!row)
			{
				row = make_anonymous(table, WV_DISPLAY_TABLE_ROW, WV_EL_ANONYMOUS);
				if (!row)
				{
					continue;
				}
				add_child(table, row);
			}
			add_child(row, child);
			continue;
		}
		row = NULL;
		add_child(table, child);
	}
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		wv_box* child = b->children.p[i];
		if (child->type == WV_EL_ANONYMOUS && child->css->display == WV_DISPLAY_TABLE)
		{
			wv_box_init_table(child);
			b->children.p[i] = wrap_captions(b, child);
		}
	}
}

/* A table with captions, in the wrapper box that holds them; any other box as it is. */
static wv_box* wrap_captions(wv_box* b, wv_box* table)
{
	if (table->css->display != WV_DISPLAY_TABLE)
	{
		return table;
	}
	bool captions = false;
	for (uint32_t i = 0; i < table->children.len && !captions; i++)
	{
		captions = wv_box_display(table->children.p[i]) == WV_DISPLAY_TABLE_CAPTION;
	}
	if (!captions)
	{
		return table;
	}

	/* The wrapper is the table element's principal box: what places it, and what its events and geometry are. */
	wv_box* wrapper = wv_box_make(b->doc, table->element, WV_EL_TABLE_WRAPPER,
	                              wv_table_wrapper_style(b->doc, table->css));
	if (!wrapper)
	{
		return table;
	}
	wrapper->parent = b;
	wrapper->split_style = true;
	init_edges(wrapper);
	if (table->element)
	{
		table->element->layout = wrapper;
	}
	table->element = NULL;
	table->css = wv_table_box_style(b->doc, table->css);
	table->split_style = true;
	init_edges(table);

	wv_box_vec children = table->children;
	memset(&table->children, 0, sizeof table->children);
	for (uint32_t i = 0; i < children.len; i++)
	{
		wv_box* child = children.p[i];
		if (wv_box_display(child) != WV_DISPLAY_TABLE_CAPTION)
		{
			add_child(table, child);
		}
		else if (child->css->inherited.caption_side != WV_CAPTION_SIDE_BOTTOM)
		{
			add_child(wrapper, child);
		}
	}
	add_child(wrapper, table);
	for (uint32_t i = 0; i < children.len; i++)
	{
		wv_box* child = children.p[i];
		if (wv_box_display(child) == WV_DISPLAY_TABLE_CAPTION &&
		    child->css->inherited.caption_side == WV_CAPTION_SIDE_BOTTOM)
		{
			add_child(wrapper, child);
		}
	}
	return wrapper;
}

/* Gives each run of text in a flex or grid container the anonymous block that is its item. White space at the ends of
   a run, or alone between two items, generates nothing. */
static void wrap_item_text(wv_box* b)
{
	bool any = false;
	for (uint32_t i = 0; i < b->children.len && !any; i++)
	{
		any = wv_box_is_text(b->children.p[i]);
	}
	if (!any || !wv_box_lays_out_items(b))
	{
		return;
	}

	const wv_box_vec children = b->children;
	memset(&b->children, 0, sizeof b->children);
	for (uint32_t i = 0; i < children.len;)
	{
		if (!wv_box_is_text(children.p[i]))
		{
			add_child(b, children.p[i++]);
			continue;
		}
		uint32_t next = i;
		while (next < children.len && wv_box_is_text(children.p[next]))
		{
			++next;
		}
		uint32_t start = i;
		uint32_t end = next;
		while (start < end && wv_box_is_white_space(children.p[start]))
		{
			++start;
		}
		while (end > start && wv_box_is_white_space(children.p[end - 1]))
		{
			--end;
		}
		wv_box* item = start < end ? make_anonymous(b, WV_DISPLAY_BLOCK, WV_EL_ANONYMOUS) : NULL;
		if (item)
		{
			add_child(b, item);
			for (uint32_t j = start; j < end; j++)
			{
				add_child(item, children.p[j]);
			}
		}
		i = next;
	}
}

static const char absent_attr[] = "";

static bool has_attr(const wv_element* el, const char* name)
{
	return wv_el_get_attr(el, name, absent_attr) != absent_attr;
}

/* Appends the boxes of el's children: their own, or their children's for display: contents. */
static void add_child_boxes(wv_box* b, wv_element* el, bool* after_space)
{
	/* A list's options are drawn by it. */
	if (el->type == WV_EL_FIELD)
	{
		return;
	}
	wv_document* doc = b->doc;
	/* The style of el's runs of text, looked up for the first. */
	const wv_computed* text_style = NULL;
	/* The number of the last list item, counted as wv_el_list_item_ordinal counts them one by one, and the number the
	   next takes, held at the ends of int rather than overflowing past them. */
	int ordinal = 0;
	int next = 0;
	int step = 0;
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		wv_element* child = el->children.p[i];
		const bool text = wv_el_is_text(child);
		if (!text && child->css->display == WV_DISPLAY_LIST_ITEM)
		{
			if (!step)
			{
				const bool reversed = has_attr(el, "reversed");
				step = reversed ? -1 : 1;
				const char* start = wv_el_get_attr(el, "start", NULL);
				if (!wv_empty_s(start))
				{
					next = wv_stoi(start, 1);
				}
				else if (reversed)
				{
					next = 0;
					for (uint32_t j = 0; j < el->children.len; j++)
					{
						if (wv_el_display(el->children.p[j]) == WV_DISPLAY_LIST_ITEM)
						{
							++next;
						}
					}
				}
				else
				{
					next = 1;
				}
			}
			const char* value = wv_el_get_attr(child, "value", NULL);
			ordinal = wv_empty_s(value) ? next : wv_stoi(value, next);
			next = wv_add_sat(ordinal, step);
		}

		/* Spaces that collapse into the one before them generate no box. */
		const bool space = wv_el_is_white_space(child);
		const bool collapsed = space && *after_space;
		*after_space = space;
		if (collapsed || child->skip || (!text && child->css->display == WV_DISPLAY_NONE))
		{
			forget_boxes(child);
			continue;
		}
		if (!text && child->css->display == WV_DISPLAY_CONTENTS)
		{
			child->layout = NULL;
			*after_space = false;
			add_child_boxes(b, child, after_space);
			continue;
		}

		/* A run of text has its element's inherited properties, wherever its box lands. */
		if (text && !text_style)
		{
			text_style = wv_anonymous_style(doc, el->css, WV_DISPLAY_INLINE);
		}
		wv_box* box = wv_box_make(doc, child, child->type, text ? text_style : child->css);
		if (!box)
		{
			forget_boxes(child);
			continue;
		}
		box->parent = b;
		child->layout = box;
		if (text)
		{
			box->text = child->text ? child->text : wv_empty;
			box->text_len = strlen(box->text);
			wv_box_init_text(box);
			add_child(b, box);
		}
		else
		{
			build_children(box, child);
			if (wv_box_marker_style(box) != WV_LIST_STYLE_TYPE_NONE)
			{
				wv_box* marker = wv_box_make(doc, NULL, WV_EL_MARKER, box->css);
				if (marker)
				{
					marker->parent = box;
					marker->transformed_text = wv_el_list_marker_text(child, ordinal, &doc->boxes);
					marker->text = marker->transformed_text;
					marker->text_len = strlen(marker->text);
					if (marker->text_len)
					{
						marker->size.width = wv_doc_text_width(doc, marker->text, marker->text_len, box->css->font);
						marker->size.height = box->css->font_metrics.height;
					}
					box->marker = marker;
				}
			}
			add_child(b, wrap_captions(b, box));
		}
	}
}

/* Builds this box's children from its element's: wv_box_build and the boxes it adds. */
static void build_children(wv_box* b, wv_element* el)
{
	init_edges(b);
	if (!WV_RESERVE(&b->doc->boxes, &b->children, el->children.len))
	{
		return;
	}
	bool after_space = false;
	add_child_boxes(b, el, &after_space);
	fix_table_children(b);
	wrap_item_text(b);
	wv_box_init_table(b);
}

void wv_box_init_text(wv_box* b)
{
	b->text_transform = b->css->inherited.text_transform;
	b->use_transformed = false;
	b->transformed_text = wv_empty;

	if (b->text_transform != WV_TEXT_TRANSFORM_NONE)
	{
		char* copy = (char*)dd_arena_alloc_uninit(&b->doc->boxes, b->text_len + 1, 1);
		if (copy)
		{
			memcpy(copy, b->text, b->text_len);
			copy[b->text_len] = 0;
			wv_transform_text(copy, b->text_transform);
			b->transformed_text = copy;
			b->use_transformed = true;
		}
	}

	if (wv_box_is_white_space(b))
	{
		b->transformed_text = " ";
		b->use_transformed = true;
	}
	else if (b->text_len == 1 && b->text[0] == '\t')
	{
		b->transformed_text = " ";
		b->use_transformed = true;
	}
	else if (b->text_len == 1 && (b->text[0] == '\n' || b->text[0] == '\r'))
	{
		b->transformed_text = wv_empty;
		b->use_transformed = true;
	}

	wv_font_metrics fm;
	const wv_font font = wv_box_get_font(b, &fm);

	if (wv_box_is_break(b))
	{
		b->size.height = 0;
		b->size.width = 0;
	}
	else
	{
		size_t len = 0;
		const char* text = wv_box_draw_text(b, &len);
		b->size.height = fm.height;
		b->size.width = wv_doc_text_width(b->doc, text, len, font);
	}

	b->draw_spaces = fm.draw_spaces;
}

wv_element* wv_box_event_target(const wv_box* b)
{
	for (const wv_box* box = b; box; box = box->parent)
	{
		wv_element* el = box->element;
		if (!el || wv_el_is_text(el))
		{
			continue;
		}
		/* Generated content belongs to the element that generated it. */
		while (el && (el->type == WV_EL_BEFORE || el->type == WV_EL_AFTER))
		{
			el = el->parent;
		}
		if (el)
		{
			return el;
		}
	}
	return NULL;
}

const char* wv_box_attr(const wv_box* b, const char* name, const char* def)
{
	if (b->element)
	{
		return wv_el_get_attr(b->element, name, def);
	}
	return def ? def : wv_empty;
}

const char* wv_box_tag(const wv_box* b)
{
	return b->element && b->element->tag ? b->element->tag : wv_empty;
}

const char* wv_box_image_src(const wv_box* b)
{
	return b->element && b->element->src ? b->element->src : wv_empty;
}

bool wv_boxes_push(wv_boxes* b, wv_pos p)
{
	if (b->len == b->cap)
	{
		if (b->arena == NULL || b->cap > SIZE_MAX / (4 * sizeof(wv_pos)))
		{
			return false;
		}
		const size_t cap = b->cap ? b->cap * 2 : 8;
		wv_pos* q = (wv_pos*)dd_arena_grow(b->arena, b->p, b->cap * sizeof(wv_pos), cap * sizeof(wv_pos), 8);
		if (q == NULL)
		{
			return false;
		}
		b->p = q;
		b->cap = cap;
	}
	b->p[b->len++] = p;
	return true;
}

void wv_box_get_redraw_boxes(wv_box* b, wv_boxes* boxes)
{
	/* The document position of the parent's content box. */
	int x = 0;
	int y = 0;
	for (const wv_box* box = b->parent; box; box = box->parent)
	{
		x += box->pos.x;
		y += box->pos.y;
	}

	if (wv_box_display(b) == WV_DISPLAY_INLINE || wv_box_display(b) == WV_DISPLAY_TABLE_ROW)
	{
		wv_pos_vec inline_boxes = {0};
		wv_box_get_inline_boxes(b, &inline_boxes, boxes->arena);
		for (uint32_t i = 0; i < inline_boxes.len; i++)
		{
			wv_pos pos = inline_boxes.p[i];
			pos.x += x;
			pos.y += y;
			if (!wv_boxes_push(boxes, pos))
			{
				return;
			}
		}
	}
	else
	{
		wv_pos pos = b->pos;
		if (b->css->position != WV_ELEMENT_POSITION_FIXED)
		{
			pos.x += x;
			pos.y += y;
		}
		wv_pos_add_margins(&pos, b->padding);
		wv_pos_add_margins(&pos, b->borders);
		(void)wv_boxes_push(boxes, pos);
	}
}

void wv_box_mark_dirty(wv_box* b)
{
	for (wv_box* box = b; box; box = box->parent)
	{
		if (box->cache)
		{
			box->cache->memo.epoch = -1;
			for (int i = 0; i < WV_MEASURED_WIDTHS; i++)
			{
				box->cache->measured[i].epoch = -1;
			}
			box->cache->row_item.epoch = -1;
		}
	}
}

/* Gives e's runs of text in box its new style. True when one changed size. */
static bool restyle_text(wv_box* box, const wv_element* e, bool fonts)
{
	bool resized = false;
	for (uint32_t i = 0; i < box->children.len; i++)
	{
		wv_box* child = box->children.p[i];
		if (!wv_box_is_text(child) || child->element->parent != e)
		{
			continue;
		}
		child->css = wv_anonymous_style(box->doc, e->css, WV_DISPLAY_INLINE);
		if (!fonts)
		{
			continue;
		}
		const wv_size before = child->size;
		wv_box_init_text(child);
		resized = resized || child->size.width != before.width || child->size.height != before.height;
	}
	return resized;
}

/* The anonymous block wrap_item_text gave a run of text. */
static bool is_text_item(const wv_box* box, const wv_box* child)
{
	return child->type == WV_EL_ANONYMOUS && child->css->display == WV_DISPLAY_BLOCK && wv_box_lays_out_items(box);
}

/* False when the tree has to be built again. */
static bool restyle_visit(wv_element* e, wv_style_change* needed)
{
	if (wv_el_is_text(e) || e->skip)
	{
		return true;
	}
	wv_box* box = e->layout;
	/* No box: hidden by display: none, which its subtree is too, unless the restyle showed it; or display:
	   contents; or generated content the restyle made again. */
	if (!box)
	{
		return e->css->display == WV_DISPLAY_NONE;
	}
	if (box->split_style)
	{
		return false;
	}

	bool fonts = false;
	const wv_style_change change = wv_compare_styles(box->css, e->css, &fonts);
	if (change == WV_CHANGE_BOXES)
	{
		return false;
	}
	for (uint32_t i = 0; i < box->children.len; i++)
	{
		const wv_box* child = box->children.p[i];
		/* Anonymous boxes inherit what changed, and generated content the restyle made again has left boxes whose
		   elements are gone: the tree is built again for both. */
		if (change != WV_CHANGE_NONE && child->type == WV_EL_ANONYMOUS && !is_text_item(box, child))
		{
			return false;
		}
		if (!child->element && child->type != WV_EL_ANONYMOUS && child->type != WV_EL_TABLE_WRAPPER)
		{
			return false;
		}
	}

	if (change != WV_CHANGE_NONE)
	{
		box->css = e->css;
		if (box->marker)
		{
			box->marker->css = e->css;
		}
		bool resized = restyle_text(box, e, fonts);
		for (uint32_t i = 0; i < box->children.len; i++)
		{
			wv_box* child = box->children.p[i];
			if (is_text_item(box, child))
			{
				child->css = wv_anonymous_style(box->doc, e->css, WV_DISPLAY_BLOCK);
				if (restyle_text(child, e, fonts) || change == WV_CHANGE_LAYOUT)
				{
					wv_box_mark_dirty(child);
					resized = true;
				}
			}
		}
		if (change == WV_CHANGE_LAYOUT || resized)
		{
			wv_box_mark_dirty(box);
			*needed = WV_CHANGE_LAYOUT;
		}
		else if (*needed == WV_CHANGE_NONE)
		{
			*needed = WV_CHANGE_PAINT;
		}
	}

	for (uint32_t i = 0; i < e->children.len; i++)
	{
		if (!restyle_visit(e->children.p[i], needed))
		{
			return false;
		}
	}
	return true;
}

wv_style_change wv_box_apply_restyle(wv_element* el)
{
	wv_style_change needed = WV_CHANGE_NONE;
	return restyle_visit(el, &needed) ? needed : WV_CHANGE_BOXES;
}

static bool shows_image(wv_box* b, const char* src, const char* base, const char* url)
{
	if (wv_empty_s(src))
	{
		return false;
	}
	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	const bool shows = wv_eq(wv_doc_image_url(b->doc, src, base, scratch), url);
	dd_arena_restore(scratch, mark);
	return shows;
}

void wv_box_image_arrived(wv_box* b, const char* url)
{
	bool arrived = b->type == WV_EL_IMAGE && shows_image(b, wv_box_image_src(b), wv_empty, url);
	if (!arrived && b->marker && !wv_empty_s(b->css->inherited.list_style_image))
	{
		dd_arena* scratch = &b->doc->scratch;
		const dd_arena_mark mark = dd_arena_save(scratch);
		const char* src = wv_css_parse_url(scratch, b->css->inherited.list_style_image);
		const char* base = b->css->inherited.list_style_image_baseurl;
		arrived = shows_image(b, src, base ? base : wv_empty, url);
		dd_arena_restore(scratch, mark);
	}
	if (arrived)
	{
		wv_box_mark_dirty(b);
	}
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		wv_box_image_arrived(b->children.p[i], url);
	}
}

bool wv_box_is_ancestor(const wv_box* b, const wv_box* of)
{
	for (const wv_box* box = b->parent; box; box = box->parent)
	{
		if (box == of)
		{
			return true;
		}
	}
	return false;
}

wv_pos wv_box_get_placement(const wv_box* b)
{
	wv_pos pos = b->pos;
	for (const wv_box* cur = b->parent; cur; cur = cur->parent)
	{
		pos.x += cur->pos.x;
		pos.y += cur->pos.y;
	}
	return pos;
}

void wv_box_get_content_size(const wv_box* b, wv_size* sz, int max_width)
{
	if (b->type == WV_EL_TEXT || b->type == WV_EL_SPACE)
	{
		*sz = b->size;
	}
	else if (b->type == WV_EL_IMAGE)
	{
		*sz = wv_image_size(wv_doc_find_image(b->doc, wv_box_image_src(b), NULL));
	}
	else
	{
		sz->height = 0;
		sz->width = b->css->display == WV_DISPLAY_BLOCK ? max_width : 0;
	}
}

wv_font wv_box_get_font(const wv_box* b, wv_font_metrics* fm)
{
	if (fm)
	{
		*fm = b->css->font_metrics;
	}
	return b->css->font;
}

static const wv_length no_length = {0};

wv_length wv_box_css_left(const wv_box* b)
{
	return wv_box_is_text(b) ? no_length : b->css->offsets.left;
}

wv_length wv_box_css_right(const wv_box* b)
{
	return wv_box_is_text(b) ? no_length : b->css->offsets.right;
}

wv_length wv_box_css_top(const wv_box* b)
{
	return wv_box_is_text(b) ? no_length : b->css->offsets.top;
}

wv_length wv_box_css_bottom(const wv_box* b)
{
	return wv_box_is_text(b) ? no_length : b->css->offsets.bottom;
}

wv_css_offsets wv_box_css_offsets(const wv_box* b)
{
	if (wv_box_is_text(b))
	{
		for (const wv_box* p = b->parent; p && wv_box_display(p) == WV_DISPLAY_INLINE; p = p->parent)
		{
			if (wv_box_position(p, NULL) == WV_ELEMENT_POSITION_RELATIVE)
			{
				return wv_box_css_offsets(p);
			}
		}
	}
	return b->css->offsets;
}

wv_length wv_box_css_width(const wv_box* b)
{
	if (wv_box_is_text(b))
	{
		return no_length;
	}
	return b->has_column_width ? b->column_width : b->css->width;
}

wv_length wv_box_css_height(const wv_box* b)
{
	return wv_box_is_text(b) ? no_length : b->css->height;
}

void wv_box_set_css_width(wv_box* b, wv_length w)
{
	b->column_width = w;
	b->has_column_width = true;
}

wv_element_position wv_box_position(const wv_box* b, wv_css_offsets* offsets)
{
	if (wv_box_is_text(b))
	{
		for (const wv_box* p = b->parent; p && wv_box_display(p) == WV_DISPLAY_INLINE; p = p->parent)
		{
			if (wv_box_position(p, NULL) == WV_ELEMENT_POSITION_RELATIVE)
			{
				if (offsets)
				{
					*offsets = wv_box_css_offsets(p);
				}
				return WV_ELEMENT_POSITION_RELATIVE;
			}
		}
		return WV_ELEMENT_POSITION_STATIC;
	}

	if (offsets && b->css->position != WV_ELEMENT_POSITION_STATIC)
	{
		*offsets = b->css->offsets;
	}
	return b->css->position;
}

void wv_box_calc_document_size(wv_box* b, wv_size* sz, int x, int y)
{
	if (!wv_box_is_visible(b) || b->css->position == WV_ELEMENT_POSITION_FIXED)
	{
		return;
	}
	sz->width = wv_max(sz->width, x + wv_box_right(b));
	sz->height = wv_max(sz->height, y + wv_box_bottom(b));

	if (b->css->overflow == WV_OVERFLOW_VISIBLE)
	{
		for (uint32_t i = 0; i < b->children.len; i++)
		{
			wv_box_calc_document_size(b->children.p[i], sz, x + b->pos.x, y + b->pos.y);
		}
	}

	/* The root box (<html>) covers the whole window. */
	if (!b->parent)
	{
		const wv_pos client_pos = b->doc->client_pos;
		b->pos.height = wv_max(sz->height, client_pos.height) - wv_box_cm_top(b) - wv_box_cm_bottom(b);
		b->pos.width = wv_max(sz->width, client_pos.width) - wv_box_cm_left(b) - wv_box_cm_right(b);
	}
}

void wv_box_get_redraw_box(const wv_box* b, wv_pos* pos, int x, int y)
{
	if (!wv_box_is_visible(b))
	{
		return;
	}
	const int p_left = wv_min(pos->x, x + b->pos.x - b->padding.left - b->borders.left);
	const int p_right = wv_max(wv_pos_right(*pos), x + wv_pos_right(b->pos) + b->padding.left + b->borders.left);
	const int p_top = wv_min(pos->y, y + b->pos.y - b->padding.top - b->borders.top);
	const int p_bottom = wv_max(wv_pos_bottom(*pos), y + wv_pos_bottom(b->pos) + b->padding.bottom + b->borders.bottom);

	pos->x = p_left;
	pos->y = p_top;
	pos->width = p_right - p_left;
	pos->height = p_bottom - p_top;

	if (b->css->overflow == WV_OVERFLOW_VISIBLE)
	{
		for (uint32_t i = 0; i < b->children.len; i++)
		{
			const wv_box* el = b->children.p[i];
			if (wv_box_position(el, NULL) != WV_ELEMENT_POSITION_FIXED)
			{
				wv_box_get_redraw_box(el, pos, x + b->pos.x, y + b->pos.y);
			}
		}
	}
}

/* ---- Walks -------------------------------------------------------------------------------------------------- */

void wv_box_iter_init(wv_box_iter* it, wv_box* el, wv_box_pick* go_inside, wv_box_pick* select, dd_arena* a)
{
	memset(it, 0, sizeof *it);
	it->arena = a;
	it->el = el;
	it->idx = -1;
	it->go_inside = go_inside;
	it->select = select;
}

static void iter_next_idx(wv_box_iter* it)
{
	it->idx++;
	while (it->idx >= (int)it->el->children.len && it->stack.len)
	{
		const wv_box_iter_item si = WV_BACK(&it->stack);
		it->stack.len--;
		it->idx = si.idx + 1;
		it->el = si.el;
	}
}

wv_box* wv_box_iter_next(wv_box_iter* it, bool ret_parent)
{
	iter_next_idx(it);

	while (it->idx < (int)it->el->children.len)
	{
		wv_box* el = it->el->children.p[it->idx];
		if (el->children.len && it->go_inside(el))
		{
			const wv_box_iter_item si = {it->idx, it->el};
			if (!WV_PUSH(it->arena, &it->stack, si))
			{
				return NULL;
			}
			it->el = el;
			it->idx = -1;
			if (ret_parent)
			{
				return el;
			}
			iter_next_idx(it);
		}
		else if (it->select(el))
		{
			return el;
		}
		else
		{
			iter_next_idx(it);
		}
	}
	return NULL;
}

bool wv_box_pick_inline(const wv_box* b)
{
	return wv_box_display(b) == WV_DISPLAY_INLINE || wv_box_display(b) == WV_DISPLAY_INLINE_TEXT;
}

bool wv_box_pick_row_group(const wv_box* b)
{
	return is_row_group(wv_box_display(b));
}

bool wv_box_pick_row(const wv_box* b)
{
	return wv_box_display(b) == WV_DISPLAY_TABLE_ROW;
}

bool wv_box_pick_cell(const wv_box* b)
{
	return wv_box_display(b) == WV_DISPLAY_TABLE_CELL;
}
