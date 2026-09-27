/* wv_element.c - The DOM element: its making, attributes and presentational hints, the cascade into it, selector
   matching, generated content and pointer events. Layout is the box tree's: wv_box.c. */

#include "wv_internal.h"

static const char* el_strndup(wv_element* el, const char* p, size_t n)
{
	return wv_strndup(&el->doc->arena, p, n);
}

wv_element* wv_element_make(wv_document* doc, wv_element_type type, const char* text)
{
	wv_element* el = dd_arena_alloc(&doc->arena, sizeof *el, _Alignof(wv_element));
	if (!el)
	{
		return NULL;
	}
	el->type = type;
	el->doc = doc;
	el->id = wv_empty;
	el->cls = wv_empty;
	el->text = text ? wv_strdup(&doc->arena, text) : wv_empty;
	el->src = wv_empty;
	el->tag = wv_empty;
	el->css = wv_computed_initial();
	if (type == WV_EL_BEFORE)
	{
		el->tag = "::before";
	}
	else if (type == WV_EL_AFTER)
	{
		el->tag = "::after";
	}
	else if (type == WV_EL_CDATA || type == WV_EL_COMMENT)
	{
		el->skip = true;
	}
	return el;
}

wv_element* wv_el_make_text(wv_element* parent, wv_element_type type, const char* p, size_t n)
{
	wv_element* el = wv_element_make(parent->doc, type, NULL);
	if (el)
	{
		el->text = el_strndup(parent, p, n);
	}
	return el;
}

/* An element dropped from the tree: a box outlives it only until the next box tree, painting as it was, and
   events pass it by. */
static void element_release(wv_element* el)
{
	if (el->layout)
	{
		el->layout->element = NULL;
		el->layout->text = wv_empty;
		el->layout->text_len = 0;
		el->layout = NULL;
	}
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		element_release(el->children.p[i]);
	}
}

static void remove_child_at(wv_element* el, uint32_t at)
{
	element_release(el->children.p[at]);
	WV_REMOVE(&el->children, at);
}

static void clear_children(wv_element* el)
{
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		element_release(el->children.p[i]);
	}
	el->children.len = 0;
}

static bool is_raw_text(const wv_element* el)
{
	return el->type == WV_EL_STYLE || el->type == WV_EL_SCRIPT || el->type == WV_EL_SVG;
}

static void append_own_text(wv_element* el, const char* p, size_t n)
{
	const size_t len = strlen(el->text);
	char* joined = dd_arena_alloc(&el->doc->arena, len + n + 1, 1);
	if (joined)
	{
		memcpy(joined, el->text, len);
		memcpy(joined + len, p, n);
		joined[len + n] = 0;
		el->text = joined;
	}
}

wv_white_space wv_el_white_space(const wv_element* el)
{
	if (!wv_el_is_text(el))
	{
		return el->css->inherited.white_space;
	}
	return el->parent ? wv_el_white_space(el->parent) : WV_WHITE_SPACE_NORMAL;
}

bool wv_el_is_white_space(const wv_element* el)
{
	if (el->type != WV_EL_SPACE)
	{
		return false;
	}
	const wv_white_space ws = wv_el_white_space(el);
	return ws == WV_WHITE_SPACE_NORMAL || ws == WV_WHITE_SPACE_NOWRAP || ws == WV_WHITE_SPACE_PRE_LINE;
}

bool wv_el_is_ancestor(const wv_element* el, const wv_element* of)
{
	for (const wv_element* p = el->parent; p; p = p->parent)
	{
		if (p == of)
		{
			return true;
		}
	}
	return false;
}

bool wv_el_append_space(wv_element* el, const char* p, size_t n)
{
	if (is_raw_text(el))
	{
		append_own_text(el, p, n);
	}
	else
	{
		wv_el_append_child(el, wv_el_make_text(el, WV_EL_SPACE, p, n));
	}
	return true;
}

bool wv_el_append_text(wv_element* el, const char* p, size_t n)
{
	if (is_raw_text(el))
	{
		append_own_text(el, p, n);
	}
	else
	{
		wv_el_append_child(el, wv_el_make_text(el, WV_EL_TEXT, p, n));
	}
	return true;
}

bool wv_el_append_child(wv_element* el, wv_element* child)
{
	if (!child)
	{
		return false;
	}
	/* An SVG takes no children. */
	if (el->type == WV_EL_SVG)
	{
		return false;
	}
	if (el->type == WV_EL_TABLE)
	{
		const char* tag = child->tag;
		if (!wv_eq(tag, "tbody") && !wv_eq(tag, "thead") && !wv_eq(tag, "tfoot") && !wv_eq(tag, "tr") &&
		    !wv_eq(tag, "caption") && !wv_eq(tag, "colgroup"))
		{
			return false;
		}
	}
	if (!WV_PUSH(&el->doc->arena, &el->children, child))
	{
		return false;
	}
	child->parent = el;
	return true;
}

static wv_attr* find_attr(const wv_element* el, const char* name, size_t len)
{
	for (uint32_t i = 0; i < el->attrs.len; i++)
	{
		if (wv_ieq_n(name, len, el->attrs.p[i].name))
		{
			return &el->attrs.p[i];
		}
	}
	return NULL;
}

void wv_el_set_attr(wv_element* el, const char* name, size_t name_len, const char* val, size_t val_len)
{
	if (!name_len)
	{
		return;
	}
	const char* value = el_strndup(el, val, val_len);
	wv_attr* attr = find_attr(el, name, name_len);
	if (attr)
	{
		attr->value = value;
	}
	else
	{
		const wv_attr made = {el_strndup(el, name, name_len), value};
		if (!WV_PUSH(&el->doc->arena, &el->attrs, made))
		{
			return;
		}
	}
	/* Selector bucketing reads these in the cascade, before parse_styles, so they are live as soon as the parser
	   sets them. */
	if (wv_ieq_n(name, name_len, "id"))
	{
		el->id = value;
	}
	else if (wv_ieq_n(name, name_len, "class"))
	{
		el->cls = value;
	}
	else if (wv_ieq_n(name, name_len, "style"))
	{
		/* Parsed once: every cascade merges the same declarations last. */
		wv_style* st = dd_arena_alloc(&el->doc->arena, sizeof *st, _Alignof(wv_style));
		if (st)
		{
			wv_style_add(st, &el->doc->arena, value, "");
			el->inline_style = st;
		}
	}
}

const char* wv_el_get_attr(const wv_element* el, const char* name, const char* def)
{
	const wv_attr* attr = find_attr(el, name, strlen(name));
	if (attr)
	{
		return attr->value;
	}
	return def ? def : wv_empty;
}

static bool is_token_space(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

/* The next whitespace-delimited token of [*s, end): false when there is none. */
static bool next_token(const char** s, const char* end, const char** tok, size_t* n)
{
	const char* p = *s;
	while (p < end && is_token_space(*p))
	{
		p++;
	}
	const char* start = p;
	while (p < end && !is_token_space(*p))
	{
		p++;
	}
	*s = p;
	*tok = start;
	*n = (size_t)(p - start);
	return *n > 0;
}

/* Every whitespace-delimited token of needles also in haystack, ignoring case. Scanned in place. */
static bool contains_all_tokens(const char* haystack, const char* needles)
{
	const char* hay_end = haystack + strlen(haystack);
	const char* rest = needles;
	const char* rest_end = needles + strlen(needles);
	const char* needle;
	size_t needle_len;
	while (next_token(&rest, rest_end, &needle, &needle_len))
	{
		const char* scan = haystack;
		const char* tok;
		size_t tok_len;
		bool found = false;
		while (!found && next_token(&scan, hay_end, &tok, &tok_len))
		{
			found = tok_len == needle_len && wv_nicmp(tok, needle, tok_len) == 0;
		}
		if (!found)
		{
			return false;
		}
	}
	return true;
}

/* ---- Selector matching ------------------------------------------------------------------------------------- */

static bool is_only_child(const wv_element* parent, const wv_element* el, bool of_type)
{
	int count = 0;
	for (uint32_t i = 0; i < parent->children.len; i++)
	{
		const wv_element* child = parent->children.p[i];
		if (wv_el_display(child) != WV_DISPLAY_INLINE_TEXT)
		{
			if (!of_type || wv_eq(el->tag, child->tag))
			{
				count++;
			}
			if (count > 1)
			{
				break;
			}
		}
	}
	return count <= 1;
}

static bool nth_matches(int idx, int num, int off)
{
	if (num != 0)
	{
		/* An+B matches when (idx - B) is a non-negative multiple of A, which for a negative A counts back. */
		const int64_t steps = (int64_t)idx - off;
		return steps % num == 0 && steps / num >= 0;
	}
	return idx == off;
}

static bool is_nth_child(const wv_element* parent, const wv_element* el, int num, int off, bool of_type, bool last)
{
	int idx = 1;
	const uint32_t n = parent->children.len;
	for (uint32_t k = 0; k < n; k++)
	{
		const wv_element* child = parent->children.p[last ? n - 1 - k : k];
		if (wv_el_display(child) == WV_DISPLAY_INLINE_TEXT)
		{
			continue;
		}
		if (!of_type || wv_eq(el->tag, child->tag))
		{
			if (el == child)
			{
				return nth_matches(idx, num, off);
			}
			idx++;
		}
		if (el == child)
		{
			break;
		}
	}
	return false;
}

static bool has_pseudo_class(const wv_element* el, const char* name)
{
	for (uint32_t i = 0; i < el->pseudo_classes.len; i++)
	{
		if (wv_eq(el->pseudo_classes.p[i], name))
		{
			return true;
		}
	}
	return false;
}

int wv_el_select_compound(wv_element* el, const wv_element_selector* sel, bool apply_pseudo)
{
	if (wv_el_is_text(el))
	{
		return WV_SELECT_NO_MATCH;
	}
	if (!wv_empty_s(sel->tag) && !wv_eq(sel->tag, "*") && !wv_eq(el->tag, sel->tag))
	{
		return WV_SELECT_NO_MATCH;
	}

	int res = WV_SELECT_MATCH;
	for (uint32_t i = 0; i < sel->attrs.len; i++)
	{
		const wv_attr_selector* sa = &sel->attrs.p[i];
		/* Pseudo cases never read an attribute: the probe is kept out of their way. */
		const bool pseudo_case = sa->condition == WV_SELECT_PSEUDO_ELEMENT || sa->condition == WV_SELECT_PSEUDO_CLASS;
		const char* attr_value = pseudo_case ? wv_empty : wv_el_get_attr(el, sa->attribute, wv_empty);
		const size_t attr_len = strlen(attr_value);
		const size_t val_len = sa->val ? strlen(sa->val) : 0;
		const char* val = sa->val ? sa->val : wv_empty;

		switch (sa->condition)
		{
		case WV_SELECT_EXISTS:
			if (!find_attr(el, sa->attribute, strlen(sa->attribute)))
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_EQUAL:
			if (!attr_len)
			{
				return WV_SELECT_NO_MATCH;
			}
			if (wv_eq(sa->attribute, "class"))
			{
				/* Every token of the selector in the element's class list. */
				if (!contains_all_tokens(attr_value, val))
				{
					return WV_SELECT_NO_MATCH;
				}
			}
			else if (!wv_ieq(val, attr_value))
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_CONTAIN_STR:
			if (!attr_len || !strstr(attr_value, val))
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_CONTAIN_WORD:
			if (!attr_len || !contains_all_tokens(attr_value, val))
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_DASH_MATCH:
			if (!wv_ieq(attr_value, val) &&
			    !(attr_len > val_len && attr_value[val_len] == '-' && wv_nicmp(attr_value, val, val_len) == 0))
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_START_STR:
			if (!attr_len || attr_len < val_len || wv_nicmp(attr_value, val, val_len) != 0)
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_END_STR:
			if (!attr_len || attr_len < val_len || wv_nicmp(attr_value + attr_len - val_len, val, val_len) != 0)
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_PSEUDO_ELEMENT:
			if (wv_eq(val, "after"))
			{
				res |= WV_SELECT_MATCH_WITH_AFTER;
			}
			else if (wv_eq(val, "before"))
			{
				res |= WV_SELECT_MATCH_WITH_BEFORE;
			}
			else
			{
				return WV_SELECT_NO_MATCH;
			}
			break;
		case WV_SELECT_PSEUDO_CLASS:
			if (!apply_pseudo)
			{
				res |= WV_SELECT_MATCH_PSEUDO_CLASS;
				break;
			}
			{
				const wv_element* parent = el->parent;
				const int pseudo = sa->pseudo;
				/* The root has no siblings to be counted among. */
				if (!parent && pseudo >= WV_PSEUDO_CLASS_ONLY_CHILD && pseudo <= WV_PSEUDO_CLASS_NTH_LAST_OF_TYPE)
				{
					return WV_SELECT_NO_MATCH;
				}
				switch (pseudo)
				{
				case WV_PSEUDO_CLASS_ONLY_CHILD:
					if (!is_only_child(parent, el, false))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				case WV_PSEUDO_CLASS_ONLY_OF_TYPE:
					if (!is_only_child(parent, el, true))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				case WV_PSEUDO_CLASS_FIRST_CHILD:
					if (!is_nth_child(parent, el, 0, 1, false, false))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				case WV_PSEUDO_CLASS_FIRST_OF_TYPE:
					if (!is_nth_child(parent, el, 0, 1, true, false))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				case WV_PSEUDO_CLASS_LAST_CHILD:
					if (!is_nth_child(parent, el, 0, 1, false, true))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				case WV_PSEUDO_CLASS_LAST_OF_TYPE:
					if (!is_nth_child(parent, el, 0, 1, true, true))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				case WV_PSEUDO_CLASS_NTH_CHILD:
				case WV_PSEUDO_CLASS_NTH_OF_TYPE:
				case WV_PSEUDO_CLASS_NTH_LAST_CHILD:
				case WV_PSEUDO_CLASS_NTH_LAST_OF_TYPE:
				{
					const int num = sa->nth_a;
					const int off = sa->nth_b;
					if (!num && !off)
					{
						return WV_SELECT_NO_MATCH;
					}
					const bool of_type = pseudo == WV_PSEUDO_CLASS_NTH_OF_TYPE ||
					                     pseudo == WV_PSEUDO_CLASS_NTH_LAST_OF_TYPE;
					const bool last = pseudo == WV_PSEUDO_CLASS_NTH_LAST_CHILD ||
					                  pseudo == WV_PSEUDO_CLASS_NTH_LAST_OF_TYPE;
					if (!is_nth_child(parent, el, num, off, of_type, last))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				}
				case WV_PSEUDO_CLASS_NOT:
					if (sa->negated && wv_el_select_compound(el, sa->negated, apply_pseudo))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				case WV_PSEUDO_CLASS_IS:
				case WV_PSEUDO_CLASS_WHERE:
				{
					bool any = false;
					for (uint32_t k = 0; k < sa->any_of.len && !any; k++)
					{
						any = wv_el_select_compound(el, sa->any_of.p[k], apply_pseudo) != WV_SELECT_NO_MATCH;
					}
					if (!any)
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				}
				case WV_PSEUDO_CLASS_ROOT:
					if (parent)
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				default:
					if (!has_pseudo_class(el, val))
					{
						return WV_SELECT_NO_MATCH;
					}
					break;
				}
			}
			break;
		}
	}
	return res;
}

static wv_element* find_ancestor(wv_element* el, const wv_selector* sel, bool apply_pseudo, bool* is_pseudo)
{
	for (wv_element* p = el->parent; p; p = p->parent)
	{
		const int res = wv_el_select(p, sel, apply_pseudo);
		if (res != WV_SELECT_NO_MATCH)
		{
			*is_pseudo = (res & WV_SELECT_MATCH_PSEUDO_CLASS) != 0;
			return p;
		}
	}
	return NULL;
}

static wv_element* find_adjacent_sibling(wv_element* parent, const wv_element* el, const wv_selector* sel,
                                         bool apply_pseudo, bool* is_pseudo)
{
	wv_element* prev = NULL;
	for (uint32_t i = 0; i < parent->children.len; i++)
	{
		wv_element* e = parent->children.p[i];
		if (wv_el_display(e) == WV_DISPLAY_INLINE_TEXT)
		{
			continue;
		}
		if (e == el)
		{
			if (prev)
			{
				const int res = wv_el_select(prev, sel, apply_pseudo);
				if (res != WV_SELECT_NO_MATCH)
				{
					*is_pseudo = (res & WV_SELECT_MATCH_PSEUDO_CLASS) != 0;
					return prev;
				}
			}
			return NULL;
		}
		prev = e;
	}
	return NULL;
}

static wv_element* find_sibling(wv_element* parent, const wv_element* el, const wv_selector* sel, bool apply_pseudo,
                                bool* is_pseudo)
{
	wv_element* found = NULL;
	for (uint32_t i = 0; i < parent->children.len; i++)
	{
		wv_element* e = parent->children.p[i];
		if (wv_el_display(e) == WV_DISPLAY_INLINE_TEXT)
		{
			continue;
		}
		if (e == el)
		{
			return found;
		}
		if (!found)
		{
			const int res = wv_el_select(e, sel, apply_pseudo);
			if (res != WV_SELECT_NO_MATCH)
			{
				*is_pseudo = (res & WV_SELECT_MATCH_PSEUDO_CLASS) != 0;
				found = e;
			}
		}
	}
	return NULL;
}

int wv_el_select(wv_element* el, const wv_selector* sel, bool apply_pseudo)
{
	if (wv_el_is_text(el))
	{
		return WV_SELECT_NO_MATCH;
	}
	int right = wv_el_select_compound(el, &sel->right, apply_pseudo);
	if (right == WV_SELECT_NO_MATCH)
	{
		return WV_SELECT_NO_MATCH;
	}
	if (!sel->left)
	{
		return right;
	}
	if (!el->parent)
	{
		return WV_SELECT_NO_MATCH;
	}
	bool is_pseudo = false;
	switch (sel->combinator)
	{
	case WV_COMBINATOR_DESCENDANT:
		if (!find_ancestor(el, sel->left, apply_pseudo, &is_pseudo))
		{
			return WV_SELECT_NO_MATCH;
		}
		break;
	case WV_COMBINATOR_CHILD:
	{
		const int res = wv_el_select(el->parent, sel->left, apply_pseudo);
		if (res == WV_SELECT_NO_MATCH)
		{
			return WV_SELECT_NO_MATCH;
		}
		if (right != WV_SELECT_MATCH_PSEUDO_CLASS)
		{
			right |= res;
		}
		break;
	}
	case WV_COMBINATOR_ADJACENT_SIBLING:
		if (!find_adjacent_sibling(el->parent, el, sel->left, apply_pseudo, &is_pseudo))
		{
			return WV_SELECT_NO_MATCH;
		}
		break;
	case WV_COMBINATOR_GENERAL_SIBLING:
		if (!find_sibling(el->parent, el, sel->left, apply_pseudo, &is_pseudo))
		{
			return WV_SELECT_NO_MATCH;
		}
		break;
	}
	if (is_pseudo)
	{
		right |= WV_SELECT_MATCH_PSEUDO_CLASS;
	}
	return right;
}

/* ---- Generated content ------------------------------------------------------------------------------------- */

static void remove_before_after(wv_element* el)
{
	if (el->children.len && wv_eq(el->children.p[0]->tag, "::before"))
	{
		remove_child_at(el, 0);
	}
	if (el->children.len && wv_eq(WV_BACK(&el->children)->tag, "::after"))
	{
		remove_child_at(el, el->children.len - 1);
	}
}

static wv_element* element_before(wv_element* el)
{
	if (el->children.len && wv_eq(el->children.p[0]->tag, "::before"))
	{
		return el->children.p[0];
	}
	wv_element* made = wv_element_make(el->doc, WV_EL_BEFORE, NULL);
	if (!made || !WV_INSERT(&el->doc->arena, &el->children, 0, made))
	{
		return NULL;
	}
	made->parent = el;
	return made;
}

static wv_element* element_after(wv_element* el)
{
	if (el->children.len && wv_eq(WV_BACK(&el->children)->tag, "::after"))
	{
		return WV_BACK(&el->children);
	}
	wv_element* made = wv_element_make(el->doc, WV_EL_AFTER, NULL);
	if (!made || !WV_PUSH(&el->doc->arena, &el->children, made))
	{
		return NULL;
	}
	made->parent = el;
	return made;
}

void wv_el_add_style(wv_element* el, wv_style* st)
{
	if (wv_el_is_text(el))
	{
		return;
	}
	wv_declared_add(&el->declared, &el->doc->arena, st);
}

/* Gives a selector that matched (select said `apply`) its declarations: to this element, or to its ::before or
   ::after when it names one. True when it styled this element itself. */
static bool apply_selector(wv_element* el, const wv_selector* sel, int apply)
{
	/* A pseudo-class was skipped to find the candidates; it decides now. Whatever else matched, a selector naming
	   ::before styles that box: th:first-child::before must not float the cell itself. */
	if ((apply & WV_SELECT_MATCH_PSEUDO_CLASS) && !wv_el_select(el, sel, true))
	{
		return false;
	}
	if (apply & WV_SELECT_MATCH_WITH_AFTER)
	{
		wv_element* after = element_after(el);
		if (after)
		{
			wv_el_add_style(after, sel->style);
		}
		return false;
	}
	if (apply & WV_SELECT_MATCH_WITH_BEFORE)
	{
		wv_element* before = element_before(el);
		if (before)
		{
			wv_el_add_style(before, sel->style);
		}
		return false;
	}
	wv_el_add_style(el, sel->style);
	return true;
}

static void add_text(wv_element* el, const char* txt, size_t n)
{
	size_t word = 0;
	for (size_t i = 0; i < n; i++)
	{
		const char c = txt[i];
		if (c == ' ' || c == '\t')
		{
			if (i > word)
			{
				wv_el_append_child(el, wv_el_make_text(el, WV_EL_TEXT, txt + word, i - word));
			}
			wv_el_append_child(el, wv_el_make_text(el, WV_EL_SPACE, txt + i, 1));
			word = i + 1;
		}
	}
	if (n > word)
	{
		wv_el_append_child(el, wv_el_make_text(el, WV_EL_TEXT, txt + word, n - word));
	}
}

static void add_text_s(wv_element* el, const char* txt)
{
	add_text(el, txt, strlen(txt));
}

static void add_function(wv_element* el, const char* fnc, size_t fnc_len, const char* params, size_t params_len)
{
	dd_arena* a = &el->doc->styles;
	switch (wv_value_index_n(fnc, fnc_len, "attr;counter;url", -1, ';'))
	{
	case 0:
	{
		const char* name = wv_trim_n(a, params, params_len);
		const char* value = wv_el_get_attr(el->parent, name, wv_empty);
		if (value[0])
		{
			add_text_s(el, value);
		}
		break;
	}
	case 1: break;
	case 2:
	{
		const char* p = params;
		size_t n = params_len;
		wv_trim_view(&p, &n);
		if (n && (p[0] == '\'' || p[0] == '"'))
		{
			p++;
			n--;
		}
		if (n && (p[n - 1] == '\'' || p[n - 1] == '"'))
		{
			n--;
		}
		if (n)
		{
			wv_element* img = wv_element_make(el->doc, WV_EL_IMAGE, NULL);
			if (img)
			{
				wv_el_set_attr(img, "src", 3, p, n);
				wv_el_set_attr(img, "style", 5, "display:inline-block", 20);
				wv_el_set_tag_name(img, "img", 3);
				if (wv_el_append_child(el, img))
				{
					wv_el_parse_attributes(img);
				}
			}
		}
		break;
	}
	default: break;
	}
}

static int hex_digit(char d)
{
	return d >= '0' && d <= '9' ? d - '0' : (d | 0x20) - 'a' + 10;
}

/* A ::before or ::after's children from its content: strings, with their CSS escapes, attr(), url() and the quote
   keywords; counter() is not supported and yields nothing. */
static void add_content(wv_element* el, const char* content)
{
	const size_t len = strlen(content);
	wv_sb text;
	wv_sb_init(&text, &el->doc->styles);
	size_t i = 0;
	while (i < len)
	{
		const char c = content[i];
		if (c == '"' || c == '\'')
		{
			wv_sb_clear(&text);
			for (++i; i < len && content[i] != c; ++i)
			{
				if (content[i] != '\\' || i + 1 >= len)
				{
					wv_sb_addc(&text, content[i]);
					continue;
				}
				/* Up to six hex digits name a code point, and one space after them ends the escape. */
				uint32_t code_point = 0;
				size_t digits = 0;
				while (digits < 6 && i + 1 < len && isxdigit((unsigned char)content[i + 1]))
				{
					code_point = code_point * 16 + (uint32_t)hex_digit(content[++i]);
					++digits;
				}
				if (digits == 0)
				{
					const char escaped = content[++i];
					if (escaped != '\n')
					{
						wv_sb_addc(&text, escaped);
					}
				}
				else
				{
					if (i + 1 < len && content[i + 1] == ' ')
					{
						++i;
					}
					if (code_point == 0 || code_point > 0x10FFFF)
					{
						code_point = 0xFFFD;
					}
					wv_sb_utf8(&text, code_point);
				}
			}
			++i;
			add_text(el, text.p ? text.p : wv_empty, text.len);
		}
		else if (isalpha((unsigned char)c) || c == '-')
		{
			const size_t start = i;
			while (i < len && (isalnum((unsigned char)content[i]) || content[i] == '-' || content[i] == '_'))
			{
				++i;
			}
			const char* name = content + start;
			const size_t name_len = i - start;
			if (i < len && content[i] == '(')
			{
				const size_t close = wv_find_c(content, ')', i);
				const size_t params_len = close == WV_NPOS ? len - i - 1 : close - i - 1;
				add_function(el, name, name_len, content + i + 1, params_len);
				i = close == WV_NPOS ? len : close + 1;
			}
			else if (wv_ieq_n(name, name_len, "open-quote"))
			{
				add_text_s(el, "\xE2\x80\x9C");
			}
			else if (wv_ieq_n(name, name_len, "close-quote"))
			{
				add_text_s(el, "\xE2\x80\x9D");
			}
		}
		else if (c == '/')
		{
			/* What follows is the content's alternative text, for assistive technology: nothing to draw. */
			break;
		}
		else
		{
			++i;
		}
	}
}

static bool generated(wv_element* pseudo)
{
	const char* content = wv_trim(&pseudo->doc->styles, wv_el_get_style_property(pseudo, WV_PROP_CONTENT, false, NULL));
	if (!content[0] || wv_ieq(content, "none") || wv_ieq(content, "normal"))
	{
		return false;
	}
	clear_children(pseudo);
	add_content(pseudo, content);
	return true;
}

/* After the cascade: drops a ::before or ::after whose content is none or normal, as a browser never generates
   one, and builds the others' children from their content. */
static void generate_pseudo_content(wv_element* el)
{
	if (el->children.len && el->children.p[0]->type == WV_EL_BEFORE && !generated(el->children.p[0]))
	{
		remove_child_at(el, 0);
	}
	if (el->children.len && WV_BACK(&el->children)->type == WV_EL_AFTER && !generated(WV_BACK(&el->children)))
	{
		remove_child_at(el, el->children.len - 1);
	}
}

/* ---- The cascade ------------------------------------------------------------------------------------------- */

/* The next class of a class attribute: split at spaces, never inside quotes, each trimmed, empty ones skipped. */
static bool next_class(const char** s, const char** tok, size_t* n)
{
	const char* p = *s;
	for (;;)
	{
		while (*p == ' ')
		{
			p++;
		}
		if (!*p)
		{
			*s = p;
			return false;
		}
		const char* start = p;
		char quote = 0;
		while (*p && (quote || *p != ' '))
		{
			if (quote)
			{
				if (*p == quote)
				{
					quote = 0;
				}
			}
			else if (*p == '"' || *p == '\'')
			{
				quote = *p;
			}
			p++;
		}
		size_t len = (size_t)(p - start);
		wv_trim_view(&start, &len);
		if (len)
		{
			*s = p;
			*tok = start;
			*n = len;
			return true;
		}
	}
}

/* The n bytes at p lowercased, in buf when they fit; p itself when the arena refuses. */
static const char* lower_key(char* buf, size_t cap, dd_arena* a, const char* p, size_t n)
{
	char* out = n < cap ? buf : dd_arena_alloc(a, n + 1, 1);
	if (!out)
	{
		return p;
	}
	for (size_t i = 0; i < n; i++)
	{
		out[i] = (char)wv_ascii_lower((unsigned char)p[i]);
	}
	out[n] = 0;
	return out;
}

typedef struct features
{
	uint32_t local[32];
	uint32_t* p;
	uint32_t len;
	uint32_t cap;
} features;

static void features_add(features* f, dd_arena* a, uint32_t h)
{
	if (f->len == f->cap)
	{
		const uint32_t cap = f->cap * 2;
		uint32_t* grown = dd_arena_alloc(a, cap * sizeof *grown, _Alignof(uint32_t));
		if (!grown)
		{
			return;
		}
		memcpy(grown, f->p, f->len * sizeof *grown);
		f->p = grown;
		f->cap = cap;
	}
	f->p[f->len++] = h;
}

static int compare_rank(const void* a, const void* b)
{
	const wv_selector* x = *(const wv_selector* const*)a;
	const wv_selector* y = *(const wv_selector* const*)b;
	return x->rank < y->rank ? -1 : x->rank > y->rank ? 1 : 0;
}

void wv_el_apply_stylesheet(wv_element* el, const wv_css* styles, wv_ancestor_filter* ancestors)
{
	switch (el->type)
	{
	case WV_EL_BEFORE:
	case WV_EL_AFTER:
	case WV_EL_TEXT:
	case WV_EL_SPACE:
	case WV_EL_STYLE:
	case WV_EL_SCRIPT: return;
	case WV_EL_SVG:
	case WV_EL_HTML:
	case WV_EL_ANCHOR:
	case WV_EL_BASE:
	case WV_EL_BODY:
	case WV_EL_BREAK:
	case WV_EL_CDATA:
	case WV_EL_COMMENT:
	case WV_EL_DIV:
	case WV_EL_FIELD:
	case WV_EL_FONT:
	case WV_EL_IMAGE:
	case WV_EL_LINK:
	case WV_EL_PARA:
	case WV_EL_TABLE:
	case WV_EL_TD:
	case WV_EL_TITLE:
	case WV_EL_TR:
	case WV_EL_MARKER:
	case WV_EL_ANONYMOUS:
	case WV_EL_TABLE_WRAPPER: break;
	}

	wv_document* doc = el->doc;
	dd_arena* scratch = &doc->styles;
	if (el->type == WV_EL_ANCHOR && wv_el_get_attr(el, "href", wv_empty)[0] && !has_pseudo_class(el, "link"))
	{
		WV_PUSH(&doc->arena, &el->pseudo_classes, "link");
	}

	remove_before_after(el);
	el->used_styles.len = 0;

	/* This element's features, lowercase as the selectors are: they choose the buckets probed here and go into the
	   ancestor filter for the children. */
	features feats;
	feats.p = feats.local;
	feats.len = 0;
	feats.cap = 32;

	/* A small candidate list from the buckets that could match this element's rightmost compound, instead of
	   every selector in the sheet. */
	const wv_selector_list* probe[32];
	size_t probe_count = 0;
	if (styles->universal.len)
	{
		probe[probe_count++] = &styles->universal;
	}
	char buf[128];
	const size_t tag_len = strlen(el->tag);
	if (tag_len)
	{
		/* The parser lowercased the tag already. */
		const wv_selector_list* list = wv_css_bucket(&styles->by_tag, el->tag, tag_len);
		if (list && list->len && probe_count < 32)
		{
			probe[probe_count++] = list;
		}
		features_add(&feats, scratch, wv_ancestor_hash('t', el->tag, tag_len));
	}
	const size_t id_len = strlen(el->id);
	if (id_len)
	{
		const char* id = lower_key(buf, sizeof buf, scratch, el->id, id_len);
		const wv_selector_list* list = wv_css_bucket(&styles->by_id, id, id_len);
		if (list && list->len && probe_count < 32)
		{
			probe[probe_count++] = list;
		}
		features_add(&feats, scratch, wv_ancestor_hash('#', id, id_len));
	}
	const char* cls = el->cls;
	const char* tok;
	size_t tok_len;
	while (next_class(&cls, &tok, &tok_len))
	{
		const char* key = lower_key(buf, sizeof buf, scratch, tok, tok_len);
		const wv_selector_list* list = wv_css_bucket(&styles->by_class, key, tok_len);
		if (list && list->len && probe_count < 32)
		{
			probe[probe_count++] = list;
		}
		features_add(&feats, scratch, wv_ancestor_hash('.', key, tok_len));
	}

	/* A selector keyed by the classes {a, b} is in both buckets, so the lists are merged in cascade rank and
	   duplicates dropped. The buffer is the document's: this loop is done with it before any child needs it. */
	const wv_selector* const* candidates = NULL;
	uint32_t candidate_count = 0;
	if (probe_count == 1)
	{
		candidates = probe[0]->p;
		candidate_count = probe[0]->len;
	}
	else if (probe_count > 1)
	{
		uint32_t total = 0;
		for (size_t i = 0; i < probe_count; i++)
		{
			total += probe[i]->len;
		}
		if (WV_RESERVE(&doc->arena, &doc->candidates, total))
		{
			doc->candidates.len = 0;
			for (size_t i = 0; i < probe_count; i++)
			{
				memcpy(doc->candidates.p + doc->candidates.len, probe[i]->p, probe[i]->len * sizeof *probe[i]->p);
				doc->candidates.len += probe[i]->len;
			}
			qsort(doc->candidates.p, doc->candidates.len, sizeof *doc->candidates.p, compare_rank);
			uint32_t unique = 0;
			for (uint32_t i = 0; i < doc->candidates.len; i++)
			{
				if (!unique || doc->candidates.p[unique - 1] != doc->candidates.p[i])
				{
					doc->candidates.p[unique++] = doc->candidates.p[i];
				}
			}
			doc->candidates.len = unique;
			candidates = doc->candidates.p;
			candidate_count = unique;
		}
	}

	for (uint32_t i = 0; i < candidate_count; i++)
	{
		const wv_selector* sel = candidates[i];
		if (!wv_selector_media_valid(sel))
		{
			continue;
		}
		/* The bucket narrows by the rightmost key; the selector's tag may still disqualify: "a.foo" is in the
		   bucket foo but applies only to <a>. */
		const char* sel_tag = sel->right.tag;
		if (!wv_empty_s(sel_tag) && !wv_eq(sel_tag, "*") && !wv_eq(sel_tag, el->tag))
		{
			continue;
		}
		/* An ancestor the selector needs that none of this element's ancestors is. */
		bool possible = true;
		for (uint32_t k = 0; k < sel->ancestor_hashes.len && possible; k++)
		{
			possible = wv_ancestor_may_contain(ancestors, sel->ancestor_hashes.p[k]);
		}
		if (!possible)
		{
			continue;
		}
		const int apply = wv_el_select(el, sel, false);
		if (apply != WV_SELECT_NO_MATCH)
		{
			wv_used_selector us;
			us.selector = sel;
			us.used = apply_selector(el, sel, apply);
			WV_PUSH(&doc->arena, &el->used_styles, us);
		}
	}
	generate_pseudo_content(el);

	if (!el->children.len)
	{
		return;
	}
	for (uint32_t i = 0; i < feats.len; i++)
	{
		wv_ancestor_add(ancestors, feats.p[i]);
	}
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		wv_el_apply_stylesheet(el->children.p[i], styles, ancestors);
	}
	for (uint32_t i = 0; i < feats.len; i++)
	{
		wv_ancestor_remove(ancestors, feats.p[i]);
	}
}

typedef struct var_ctx
{
	const wv_element* el;
} var_ctx;

static const char* resolve_custom_property(void* ctx, const char* name)
{
	const wv_element* from = ((const var_ctx*)ctx)->el;
	char buf[256];
	const char* key = lower_key(buf, sizeof buf, &from->doc->styles, name, strlen(name));
	for (const wv_element* el = from; el; el = el->parent)
	{
		if (!el->declared.custom.count)
		{
			continue;
		}
		const char* val = wv_declared_find_custom(&el->declared, key);
		if (val && val[0])
		{
			return val;
		}
	}
	return wv_empty;
}

const char* wv_el_substitute_vars(const wv_element* el, const char* value)
{
	var_ctx ctx = {el};
	return wv_substitute_var_references(&el->doc->styles, value, resolve_custom_property, &ctx);
}

const char* wv_el_get_style_property(const wv_element* el, wv_prop name, bool inherited, const char* def)
{
	if (!def)
	{
		def = wv_empty;
	}
	if (wv_el_is_text(el))
	{
		if (inherited && el->parent)
		{
			return wv_el_get_style_property(el->parent, name, inherited, def);
		}
		return def;
	}
	const char* found = wv_declared_get(&el->declared, name);
	bool pass_parent = false;
	bool explicit_inherit = false;
	if (el->parent)
	{
		if (found[0] && wv_ieq(found, "inherit"))
		{
			pass_parent = true;
			explicit_inherit = true;
		}
		else if (!found[0] && inherited)
		{
			pass_parent = true;
		}
	}
	if (pass_parent)
	{
		const char* from_parent = wv_el_get_style_property(el->parent, name, inherited || explicit_inherit, def);
		if (from_parent[0])
		{
			return from_parent;
		}
	}
	if (!found[0])
	{
		found = def;
	}
	return wv_el_substitute_vars(el, found);
}

/* Adds s to a data: URL, which ends at a '#' and reads "%xx" as a byte. */
static void add_escaped(wv_sb* b, const char* s, bool quoted)
{
	for (; *s; s++)
	{
		switch (*s)
		{
		case '%': wv_sb_adds(b, "%25"); break;
		case '#': wv_sb_adds(b, "%23"); break;
		case '"': wv_sb_adds(b, quoted ? "&quot;" : "\""); break;
		default: wv_sb_addc(b, *s); break;
		}
	}
}

static void add_svg_attr(wv_sb* b, const char* name, const char* value)
{
	wv_sb_addc(b, ' ');
	add_escaped(b, name, true);
	wv_sb_adds(b, "=\"");
	add_escaped(b, value, true);
	wv_sb_addc(b, '"');
}

const char* wv_el_svg_url(wv_element* el)
{
	const wv_color color = el->css->inherited.color;
	const char* fill = el->css->inherited.fill;
	for (size_t i = 0; i < sizeof el->svg_urls / sizeof el->svg_urls[0]; i++)
	{
		const wv_svg_url* made = &el->svg_urls[i];
		if (made->url && wv_eq(made->fill, fill) && memcmp(&made->color, &color, sizeof color) == 0)
		{
			return made->url;
		}
	}

	wv_document* doc = el->doc;
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	wv_sb b;
	wv_sb_init(&b, &doc->scratch);
	wv_sb_adds(&b, "data:image/svg+xml,<svg");
	for (uint32_t i = 0; i < el->attrs.len; i++)
	{
		const char* name = el->attrs.p[i].name;
		if (!wv_ieq(name, "color") && !(fill[0] && wv_ieq(name, "fill")))
		{
			add_svg_attr(&b, name, el->attrs.p[i].value);
		}
	}
	char hex[16];
	snprintf(hex, sizeof hex, "#%02x%02x%02x", color.red, color.green, color.blue);
	add_svg_attr(&b, "color", hex);
	if (fill[0])
	{
		add_svg_attr(&b, "fill", fill);
	}
	wv_sb_addc(&b, '>');
	add_escaped(&b, el->text, false);
	wv_sb_adds(&b, "</svg>");
	const char* url = wv_strdup(&doc->arena, wv_sb_str(&b));
	dd_arena_restore(&doc->scratch, mark);

	el->svg_urls[1] = el->svg_urls[0];
	el->svg_urls[0] = (wv_svg_url){url, fill, color};
	wv_doc_load_image(doc, url, wv_empty);
	return url;
}

void wv_el_parse_styles(wv_element* el)
{
	if (wv_el_is_text(el))
	{
		return;
	}
	wv_document* doc = el->doc;
	el->id = wv_el_get_attr(el, "id", wv_empty);
	el->cls = wv_el_get_attr(el, "class", wv_empty);
	if (el->inline_style)
	{
		wv_declared_add(&el->declared, &doc->arena, el->inline_style);
	}

	wv_el_compute_style(el);
	const wv_computed* cs = el->css;
	if (cs->display == WV_DISPLAY_LIST_ITEM && !wv_empty_s(cs->inherited.list_style_image))
	{
		wv_doc_load_image(doc, wv_css_parse_url(&doc->arena, cs->inherited.list_style_image),
		                  cs->inherited.list_style_image_baseurl);
	}
	if (!wv_empty_s(cs->bg.image))
	{
		wv_doc_load_image(doc, cs->bg.image, cs->bg.baseurl ? cs->bg.baseurl : wv_empty);
	}
	if (cs->mask)
	{
		wv_doc_load_image(doc, cs->mask->image, cs->mask->baseurl);
	}

	for (uint32_t i = 0; i < el->children.len; i++)
	{
		wv_el_parse_styles(el->children.p[i]);
	}

	if (el->type == WV_EL_IMAGE && el->src[0] && !el->loaded)
	{
		el->loaded = true;
		wv_doc_load_image(doc, el->src, wv_empty);
	}
	else if (el->type == WV_EL_SVG)
	{
		(void)wv_el_svg_url(el);
	}
}

/* ---- Attributes -------------------------------------------------------------------------------------------- */

static wv_style* hints(wv_element* el)
{
	if (!el->hints_store)
	{
		el->hints_store = dd_arena_alloc(&el->doc->arena, sizeof *el->hints_store, _Alignof(wv_style));
		if (!el->hints_store)
		{
			return NULL;
		}
	}
	el->hints = el->hints_store;
	return el->hints;
}

static void hint(wv_element* el, const char* name, const char* value)
{
	wv_style* st = hints(el);
	if (st)
	{
		wv_style_add_property(st, &el->doc->arena, name, value, "", false);
	}
}

static void reset_hints(wv_element* el)
{
	el->hints = NULL;
	if (el->hints_store)
	{
		el->hints_store->props.len = 0;
		wv_map_clear(&el->hints_store->custom);
	}
}

static void hint_attr(wv_element* el, const char* attr, const char* name)
{
	const char* value = wv_el_get_attr(el, attr, wv_empty);
	if (value[0])
	{
		hint(el, name, value);
	}
}

static bool all_hex(const char* s)
{
	for (; *s; s++)
	{
		if (!isxdigit((unsigned char)*s))
		{
			return false;
		}
	}
	return true;
}

/* HTML's presentational attributes, as declarations below every CSS rule. */
void wv_el_add_presentational_hints(wv_element* el)
{
	dd_arena* a = &el->doc->arena;
	const wv_element_type type = el->type;
	/* The legacy presentational colour, still common on table layouts. */
	if (type == WV_EL_TR || type == WV_EL_TD || type == WV_EL_TABLE || type == WV_EL_BODY)
	{
		const char* bgcolor = wv_el_get_attr(el, "bgcolor", wv_empty);
		if (bgcolor[0])
		{
			const size_t n = strlen(bgcolor);
			if ((n == 3 || n == 6) && all_hex(bgcolor))
			{
				bgcolor = wv_concat(a, "#", bgcolor);
			}
			hint(el, "background-color", bgcolor);
		}
	}

	if (type == WV_EL_TR)
	{
		hint_attr(el, "align", "text-align");
		hint_attr(el, "valign", "vertical-align");
	}
	else if (type == WV_EL_TD)
	{
		hint_attr(el, "width", "width");
		const char* background = wv_el_get_attr(el, "background", wv_empty);
		if (background[0])
		{
			hint(el, "background-image", wv_concat3(a, "url('", background, "')"));
		}
		hint_attr(el, "align", "text-align");
		hint_attr(el, "valign", "vertical-align");
	}
	else if (type == WV_EL_TABLE)
	{
		hint_attr(el, "width", "width");
		const char* align = wv_el_get_attr(el, "align", wv_empty);
		if (align[0])
		{
			switch (wv_value_index(align, "left;center;right", -1))
			{
			case 1:
				hint(el, "margin-left", "auto");
				hint(el, "margin-right", "auto");
				break;
			case 2:
				hint(el, "margin-left", "auto");
				hint(el, "margin-right", "0");
				break;
			default: break;
			}
		}
		const char* cellspacing = wv_el_get_attr(el, "cellspacing", wv_empty);
		if (cellspacing[0])
		{
			hint(el, "border-spacing", wv_concat3(a, cellspacing, " ", cellspacing));
		}
		hint_attr(el, "border", "border-width");
	}
	else if (type == WV_EL_PARA)
	{
		hint_attr(el, "align", "text-align");
	}

	if (type == WV_EL_IMAGE)
	{
		el->src = wv_el_get_attr(el, wv_eq(el->tag, "video") ? "poster" : "src", wv_empty);
		hint_attr(el, "height", "height");
		hint_attr(el, "width", "width");
	}
	else if (type == WV_EL_SVG)
	{
		hint_attr(el, "width", "width");
		hint_attr(el, "height", "height");
	}
	else if (type == WV_EL_FONT)
	{
		hint_attr(el, "color", "color");
		hint_attr(el, "face", "font-family");
		const char* size = wv_el_get_attr(el, "size", wv_empty);
		if (size[0])
		{
			const int sz = wv_stoi(size, 0);
			if (sz <= 1)
			{
				hint(el, "font-size", "x-small");
			}
			else if (sz >= 6)
			{
				hint(el, "font-size", "xx-large");
			}
			else
			{
				static const char* const sizes[] = {"small", "medium", "large", "x-large"};
				hint(el, "font-size", sizes[sz - 2]);
			}
		}
	}
	else if (type == WV_EL_DIV)
	{
		hint_attr(el, "align", "text-align");
	}
	else if (type == WV_EL_BREAK)
	{
		hint_attr(el, "clear", "clear");
	}
}

void wv_el_parse_attributes(wv_element* el)
{
	wv_document* doc = el->doc;
	/* Every cascade starts from nothing: the hints, then the matched rules, then the style attribute. Without
	   this, a declaration whose rule stopped applying - a media query that no longer matches - stayed. */
	wv_declared_clear(&el->declared);
	reset_hints(el);
	wv_el_add_presentational_hints(el);
	if (el->hints)
	{
		wv_declared_add(&el->declared, &doc->arena, el->hints);
	}

	if (el->type == WV_EL_TITLE)
	{
		wv_doc_set_caption(doc, wv_el_get_text(el, &doc->arena));
	}
	else if (el->type == WV_EL_STYLE)
	{
		if (!el->loaded)
		{
			el->loaded = true;
			wv_doc_add_stylesheet(doc, el->text, "", wv_el_get_attr(el, "media", wv_empty), wv_doc_next_sheet(doc));
		}
	}
	else if (el->type == WV_EL_LINK)
	{
		if (!el->loaded)
		{
			el->loaded = true;
			const char* rel = wv_el_get_attr(el, "rel", wv_empty);
			if (wv_eq(rel, "stylesheet"))
			{
				const char* media = wv_el_get_attr(el, "media", wv_empty);
				const char* href = wv_el_get_attr(el, "href", wv_empty);
				if (href[0])
				{
					wv_doc_import_css(doc, href, wv_empty, media, NULL, wv_doc_next_sheet(doc));
				}
			}
			else
			{
				wv_doc_link(doc, el);
			}
		}
	}
	else if (el->type == WV_EL_BASE)
	{
		wv_doc_set_base_url(doc, wv_el_get_attr(el, "href", wv_empty));
	}

	for (uint32_t i = 0; i < el->children.len; i++)
	{
		wv_el_parse_attributes(el->children.p[i]);
	}
}

static void get_text(const wv_element* el, wv_sb* out)
{
	switch (el->type)
	{
	case WV_EL_CDATA:
	case WV_EL_COMMENT:
	case WV_EL_TEXT:
	case WV_EL_STYLE:
	case WV_EL_SPACE: wv_sb_adds(out, el->text); return;
	case WV_EL_HTML:
	case WV_EL_ANCHOR:
	case WV_EL_BASE:
	case WV_EL_BEFORE:
	case WV_EL_AFTER:
	case WV_EL_BODY:
	case WV_EL_BREAK:
	case WV_EL_DIV:
	case WV_EL_FIELD:
	case WV_EL_FONT:
	case WV_EL_IMAGE:
	case WV_EL_LINK:
	case WV_EL_PARA:
	case WV_EL_SCRIPT:
	case WV_EL_SVG:
	case WV_EL_TABLE:
	case WV_EL_TD:
	case WV_EL_TITLE:
	case WV_EL_TR:
	case WV_EL_MARKER:
	case WV_EL_ANONYMOUS:
	case WV_EL_TABLE_WRAPPER: break;
	}
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		get_text(el->children.p[i], out);
	}
}

const char* wv_el_get_text(const wv_element* el, dd_arena* a)
{
	wv_sb out;
	wv_sb_init(&out, a);
	get_text(el, &out);
	return wv_sb_str(&out);
}

void wv_el_set_data(wv_element* el, const char* p, size_t n)
{
	/* Raw-text elements (<style>, <script>, <svg>) deliver their content as one data token rather than as words,
	   so they accumulate it too. */
	if (el->type == WV_EL_CDATA || el->type == WV_EL_COMMENT || is_raw_text(el))
	{
		append_own_text(el, p, n);
	}
}

void wv_el_set_tag_name(wv_element* el, const char* p, size_t n)
{
	el->tag = el_strndup(el, p, n);
}

/* ---- Restyling and pointer events -------------------------------------------------------------------------- */

void wv_el_refresh_styles(wv_element* el)
{
	remove_before_after(el);
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		wv_element* child = el->children.p[i];
		if (wv_el_display(child) != WV_DISPLAY_INLINE_TEXT)
		{
			wv_el_refresh_styles(child);
		}
	}

	wv_declared_clear(&el->declared);
	reset_hints(el);
	wv_el_add_presentational_hints(el);
	if (el->hints)
	{
		wv_declared_add(&el->declared, &el->doc->arena, el->hints);
	}

	for (uint32_t i = 0; i < el->used_styles.len; i++)
	{
		wv_used_selector* used = &el->used_styles.p[i];
		used->used = false;
		if (wv_selector_media_valid(used->selector))
		{
			const int apply = wv_el_select(el, used->selector, false);
			if (apply != WV_SELECT_NO_MATCH)
			{
				used->used = apply_selector(el, used->selector, apply);
			}
		}
	}
	generate_pseudo_content(el);
}

bool wv_el_find_styles_changes(wv_element* el, wv_boxes* redraw)
{
	if (wv_el_is_text(el))
	{
		return false;
	}
	bool changed = false;
	bool apply = false;
	for (uint32_t i = 0; i < el->used_styles.len && !apply; i++)
	{
		const wv_used_selector* used = &el->used_styles.p[i];
		if (wv_selector_media_valid(used->selector))
		{
			const int res = wv_el_select(el, used->selector, true);
			if ((res == WV_SELECT_NO_MATCH && used->used) || (res == WV_SELECT_MATCH && !used->used))
			{
				apply = true;
			}
		}
	}
	if (apply)
	{
		if (el->layout)
		{
			wv_box_get_redraw_boxes(el->layout, redraw);
		}
		changed = true;
		wv_el_refresh_styles(el);
		wv_el_parse_styles(el);
		wv_doc_restyled(el->doc, el);
	}
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		wv_element* child = el->children.p[i];
		if (!child->skip && wv_el_find_styles_changes(child, redraw))
		{
			changed = true;
		}
	}
	return changed;
}

bool wv_el_set_pseudo_class(wv_element* el, const char* pclass, bool add)
{
	for (uint32_t i = 0; i < el->pseudo_classes.len; i++)
	{
		if (wv_eq(el->pseudo_classes.p[i], pclass))
		{
			if (add)
			{
				return false;
			}
			WV_REMOVE(&el->pseudo_classes, i);
			return true;
		}
	}
	return add && WV_PUSH(&el->doc->arena, &el->pseudo_classes, pclass);
}

bool wv_el_on_mouse_over(wv_element* el)
{
	bool changed = false;
	for (wv_element* e = el; e; e = e->parent)
	{
		if (wv_el_set_pseudo_class(e, "hover", true))
		{
			changed = true;
		}
	}
	return changed;
}

bool wv_el_on_mouse_leave(wv_element* el)
{
	bool changed = false;
	for (wv_element* e = el; e; e = e->parent)
	{
		if (wv_el_set_pseudo_class(e, "hover", false))
		{
			changed = true;
		}
		if (wv_el_set_pseudo_class(e, "active", false))
		{
			changed = true;
		}
	}
	return changed;
}

bool wv_el_on_lbutton_down(wv_element* el)
{
	return wv_el_set_pseudo_class(el, "active", true);
}

bool wv_el_on_lbutton_up(wv_element* el)
{
	if (wv_el_set_pseudo_class(el, "active", false))
	{
		wv_el_on_click(el);
		return true;
	}
	return false;
}

void wv_el_on_click(wv_element* el)
{
	if (el->type == WV_EL_ANCHOR)
	{
		const char* href = wv_el_get_attr(el, "href", wv_empty);
		if (href[0])
		{
			wv_doc_on_anchor_click(el->doc, href, el);
		}
	}
	else if (el->parent)
	{
		wv_el_on_click(el->parent);
	}
}

const char* wv_el_get_cursor(const wv_element* el)
{
	const char* cursor = wv_el_inherited(el)->cursor;
	return cursor ? cursor : wv_empty;
}

/* ---- List markers ------------------------------------------------------------------------------------------ */

/* The number an ordered list gives this item: the list's start, or one, counted on through the items before it, or
   its own value attribute. */
int wv_el_list_item_ordinal(const wv_element* el)
{
	const wv_element* list = el->parent;
	if (!list)
	{
		return 1;
	}
	const bool reversed = find_attr(list, "reversed", 8) != NULL;
	const int step = reversed ? -1 : 1;
	const char* start = wv_el_get_attr(list, "start", wv_empty);
	int n = 1;
	if (start[0])
	{
		n = wv_stoi(start, 1);
	}
	else if (reversed)
	{
		n = 0;
		for (uint32_t i = 0; i < list->children.len; i++)
		{
			if (list->children.p[i]->css->display == WV_DISPLAY_LIST_ITEM)
			{
				n++;
			}
		}
	}
	/* n is the number the next item takes, held at the ends of int rather than overflowing past them. */
	int last = wv_add_sat(n, -step);
	for (uint32_t i = 0; i < list->children.len; i++)
	{
		const wv_element* sibling = list->children.p[i];
		if (sibling->css->display != WV_DISPLAY_LIST_ITEM)
		{
			continue;
		}
		const char* value = wv_el_get_attr(sibling, "value", wv_empty);
		last = value[0] ? wv_stoi(value, n) : n;
		if (sibling == el)
		{
			break;
		}
		n = wv_add_sat(last, step);
	}
	return last;
}

/* Bijective numbering: a, b, ... z, aa, ab ... with these digits. */
static void alphabetic(wv_sb* out, int value, const char* const* digits, int base)
{
	int at[16];
	int count = 0;
	while (value > 0 && count < 16)
	{
		--value;
		at[count++] = value % base;
		value /= base;
	}
	while (count > 0)
	{
		wv_sb_adds(out, digits[at[--count]]);
	}
}

static void latin(wv_sb* out, int value, char first)
{
	char letters[26][2];
	const char* digits[26];
	for (int i = 0; i < 26; i++)
	{
		letters[i][0] = (char)(first + i);
		letters[i][1] = 0;
		digits[i] = letters[i];
	}
	alphabetic(out, value, digits, 26);
}

static void roman(wv_sb* out, int value, bool upper)
{
	static const struct
	{
		int weight;
		const char* lower;
		const char* upper;
	} numerals[] = {{1000, "m", "M"}, {900, "cm", "CM"}, {500, "d", "D"},  {400, "cd", "CD"}, {100, "c", "C"},
	                {90, "xc", "XC"}, {50, "l", "L"},    {40, "xl", "XL"}, {10, "x", "X"},    {9, "ix", "IX"},
	                {5, "v", "V"},    {4, "iv", "IV"},   {1, "i", "I"}};
	for (size_t i = 0; i < sizeof numerals / sizeof numerals[0]; i++)
	{
		for (; value >= numerals[i].weight; value -= numerals[i].weight)
		{
			wv_sb_adds(out, upper ? numerals[i].upper : numerals[i].lower);
		}
	}
}

/* The marker a counter style writes before the item numbered n, as "3. ", or nothing for a bullet. The scripts
   this engine does not number in are counted in decimal. */
const char* wv_el_list_marker_text(const wv_element* el, int n, dd_arena* a)
{
	static const char* const greek[] = {"\xCE\xB1", "\xCE\xB2", "\xCE\xB3", "\xCE\xB4", "\xCE\xB5", "\xCE\xB6",
	                                    "\xCE\xB7", "\xCE\xB8", "\xCE\xB9", "\xCE\xBA", "\xCE\xBB", "\xCE\xBC",
	                                    "\xCE\xBD", "\xCE\xBE", "\xCE\xBF", "\xCF\x80", "\xCF\x81", "\xCF\x83",
	                                    "\xCF\x84", "\xCF\x85", "\xCF\x86", "\xCF\x87", "\xCF\x88", "\xCF\x89"};
	wv_sb text;
	wv_sb_init(&text, a);
	switch (wv_el_marker_style(el))
	{
	case WV_LIST_STYLE_TYPE_NONE:
	case WV_LIST_STYLE_TYPE_DISC:
	case WV_LIST_STYLE_TYPE_CIRCLE:
	case WV_LIST_STYLE_TYPE_SQUARE:
	case WV_LIST_STYLE_TYPE_DISCLOSURE_CLOSED:
	case WV_LIST_STYLE_TYPE_DISCLOSURE_OPEN: return wv_empty;
	case WV_LIST_STYLE_TYPE_DECIMAL_LEADING_ZERO: wv_sb_addf(&text, n >= 0 && n < 10 ? "0%d" : "%d", n); break;
	case WV_LIST_STYLE_TYPE_LOWER_ALPHA:
	case WV_LIST_STYLE_TYPE_LOWER_LATIN:
		if (n > 0)
		{
			latin(&text, n, 'a');
		}
		break;
	case WV_LIST_STYLE_TYPE_UPPER_ALPHA:
	case WV_LIST_STYLE_TYPE_UPPER_LATIN:
		if (n > 0)
		{
			latin(&text, n, 'A');
		}
		break;
	case WV_LIST_STYLE_TYPE_LOWER_ROMAN:
		if (n > 0 && n < 4000)
		{
			roman(&text, n, false);
		}
		break;
	case WV_LIST_STYLE_TYPE_UPPER_ROMAN:
		if (n > 0 && n < 4000)
		{
			roman(&text, n, true);
		}
		break;
	case WV_LIST_STYLE_TYPE_LOWER_GREEK:
		if (n > 0)
		{
			alphabetic(&text, n, greek, (int)(sizeof greek / sizeof greek[0]));
		}
		break;
	case WV_LIST_STYLE_TYPE_ARMENIAN:
	case WV_LIST_STYLE_TYPE_CJK_IDEOGRAPHIC:
	case WV_LIST_STYLE_TYPE_DECIMAL:
	case WV_LIST_STYLE_TYPE_GEORGIAN:
	case WV_LIST_STYLE_TYPE_HEBREW:
	case WV_LIST_STYLE_TYPE_HIRAGANA:
	case WV_LIST_STYLE_TYPE_HIRAGANA_IROHA:
	case WV_LIST_STYLE_TYPE_KATAKANA:
	case WV_LIST_STYLE_TYPE_KATAKANA_IROHA: break;
	}
	if (!text.len)
	{
		wv_sb_addf(&text, "%d", n);
	}
	wv_sb_adds(&text, ". ");
	return wv_sb_str(&text);
}

/* ---- The tree, read ---------------------------------------------------------------------------------------- */

dd_string wv_element_tag(const wv_element* el)
{
	return wv_s(el->tag);
}

dd_string wv_element_attr(const wv_element* el, const char* name)
{
	return wv_s(wv_el_get_attr(el, name, wv_empty));
}

size_t wv_element_child_count(const wv_element* el)
{
	return el->children.len;
}

wv_element* wv_element_child(const wv_element* el, size_t index)
{
	return index < el->children.len ? el->children.p[index] : NULL;
}

wv_element* wv_element_parent(const wv_element* el)
{
	return el->parent;
}

bool wv_element_is_text(const wv_element* el)
{
	return wv_el_is_text(el);
}

dd_string wv_element_text(const wv_element* el)
{
	return wv_el_is_text(el) ? wv_s(el->text) : wv_s(wv_empty);
}

dd_string wv_element_all_text(const wv_element* el, dd_arena* out)
{
	return wv_s(wv_el_get_text(el, out));
}

wv_box* wv_element_box(const wv_element* el)
{
	return el->layout;
}

bool wv_element_hidden(const wv_element* el)
{
	const wv_element_type t = el->type;
	if (t == WV_EL_SCRIPT || t == WV_EL_STYLE || t == WV_EL_COMMENT || t == WV_EL_TITLE || t == WV_EL_CDATA)
	{
		return true;
	}
	return el->skip || (!wv_el_is_text(el) && el->css->display == WV_DISPLAY_NONE);
}

bool wv_element_is_space(const wv_element* el)
{
	return el->type == WV_EL_SPACE;
}
