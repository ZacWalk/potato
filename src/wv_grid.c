/* wv_grid.c - The grid formatting context. An explicit grid comes from grid-template-columns, -rows and -areas;
   items are placed by line number, span or area name, and the rest auto-placed in row order; tracks are sized from
   lengths, percentages, fr, auto, min-content, max-content, minmax() and repeat() with a count. Named lines, dense
   packing, subgrid and the auto-fill and auto-fit repeats (taken as one repetition) are not supported. */

#include "wv_internal.h"

typedef enum breadth_kind
{
	BREADTH_AUTO,
	BREADTH_LENGTH, /* a length, percentage or calc() */
	BREADTH_FR,
	BREADTH_MIN_CONTENT,
	BREADTH_MAX_CONTENT,
} breadth_kind;

typedef struct track_breadth
{
	breadth_kind kind;
	float fr;
	wv_length length;
} track_breadth;

typedef struct track_size
{
	track_breadth min;
	track_breadth max;
} track_size;

typedef WV_VEC(track_size) track_sizes;

typedef struct grid_track
{
	track_size size;
	int base;
	/* How far the track may grow before free space goes to the fr tracks; -1 for unlimited. */
	int limit;
	int position;
} grid_track;

static bool track_is_flexible(const grid_track* t)
{
	return t->size.max.kind == BREADTH_FR;
}

static bool breadth_is_intrinsic(breadth_kind k)
{
	return k == BREADTH_AUTO || k == BREADTH_MIN_CONTENT || k == BREADTH_MAX_CONTENT;
}

static bool track_is_intrinsic(const grid_track* t)
{
	return breadth_is_intrinsic(t->size.min.kind) || breadth_is_intrinsic(t->size.max.kind);
}

/* A row and column span in grid coordinates, zero-based with exclusive ends. */
typedef struct grid_rect
{
	int row_start;
	int row_end;
	int column_start;
	int column_end;
} grid_rect;

typedef struct grid_item
{
	wv_box* el;
	grid_rect area;
	int min_content;
	int max_content;
} grid_item;

typedef struct grid_area
{
	const char* name;
	grid_rect rect;
} grid_area;

typedef WV_VEC(grid_area) grid_areas;

typedef enum grid_line_kind
{
	GRID_LINE_AUTO,
	GRID_LINE_NUMBER,
	GRID_LINE_SPAN,
	GRID_LINE_NAME,
} grid_line_kind;

/* One edge of an item's placement: "auto", a line number, "span n" or a name. */
typedef struct grid_line
{
	grid_line_kind type;
	int number;
	const char* name;
} grid_line;

static const char* or_empty(const char* s)
{
	return s ? s : "";
}

static grid_line parse_line(dd_arena* a, const char* text)
{
	grid_line result = {GRID_LINE_AUTO, 0, NULL};
	/* Area names are case-sensitive; the keywords are not. */
	const char* value = wv_trim(a, or_empty(text));
	if (!value[0] || wv_ieq(value, "auto"))
	{
		return result;
	}

	const wv_strs tokens = wv_split_c(a, value, ' ');
	if (tokens.len && wv_ieq(tokens.p[0], "span"))
	{
		result.type = GRID_LINE_SPAN;
		result.number = tokens.len > 1 ? wv_max(1, wv_stoi(tokens.p[1], 1)) : 1;
		return result;
	}

	char* end = NULL;
	const long number = strtol(value, &end, 10);
	if (end != value && *end == 0)
	{
		if (number == 0)
		{
			return result;
		}
		result.type = GRID_LINE_NUMBER;
		result.number = (int)number;
		return result;
	}

	result.type = GRID_LINE_NAME;
	result.name = value;
	return result;
}

static track_breadth parse_breadth(dd_arena* a, const char* token)
{
	track_breadth result;
	memset(&result, 0, sizeof result);
	const char* value = wv_trim_lower(a, token);
	const size_t len = strlen(value);
	if (wv_eq(value, "auto") || !len)
	{
		result.kind = BREADTH_AUTO;
	}
	else if (wv_eq(value, "min-content"))
	{
		result.kind = BREADTH_MIN_CONTENT;
	}
	else if (wv_eq(value, "max-content"))
	{
		result.kind = BREADTH_MAX_CONTENT;
	}
	else if (len > 2 && wv_ends_with(value, "fr") && !wv_starts_cs(value, "calc"))
	{
		result.kind = BREADTH_FR;
		/* Text that is not a number leaves the factor at its default of 1. */
		float fr = 1.0f;
		(void)wv_css_parse_number(value, len - 2, &fr);
		result.fr = fr > 0.0f ? fr : 0.0f;
	}
	else
	{
		result.kind = BREADTH_LENGTH;
		wv_length_from_string(&result.length, value, "", 0);
		if (wv_length_is_predefined(&result.length))
		{
			result.kind = BREADTH_AUTO;
		}
	}
	return result;
}

/* The comma-separated arguments of the function whose name, with its parenthesis, is name_length long. */
static wv_strs function_args(dd_arena* a, const char* value, size_t name_length)
{
	const size_t close = wv_find_last_of(value, ')');
	return wv_split_c(a, wv_substr(a, value, name_length, close == WV_NPOS ? WV_NPOS : close - name_length), ',');
}

static track_size parse_track_size(dd_arena* a, const char* token)
{
	track_size result;
	memset(&result, 0, sizeof result);
	const char* value = wv_trim_lower(a, token);

	if (wv_starts_cs(value, "minmax("))
	{
		const wv_strs args = function_args(a, value, 7);
		if (args.len == 2)
		{
			result.min = parse_breadth(a, args.p[0]);
			result.max = parse_breadth(a, args.p[1]);
			/* A flexible minimum is not allowed; it behaves as auto. */
			if (result.min.kind == BREADTH_FR)
			{
				result.min.kind = BREADTH_AUTO;
			}
		}
		return result;
	}
	if (wv_starts_cs(value, "fit-content("))
	{
		const wv_strs args = function_args(a, value, 12);
		result.min.kind = BREADTH_AUTO;
		if (args.len)
		{
			result.max = parse_breadth(a, args.p[0]);
		}
		return result;
	}

	result.max = parse_breadth(a, value);
	/* "1fr" is minmax(auto, 1fr). */
	if (result.max.kind != BREADTH_FR)
	{
		result.min = result.max;
	}
	return result;
}

/* A track list appended to out, its line names dropped and repeat() with a count expanded. A push the arena refuses
   leaves a->failed set, which layout_grid_items reports. */
static void parse_track_list(dd_arena* a, const char* text, track_sizes* out)
{
	/* The line names, [...], removed from a copy. */
	const size_t text_len = strlen(text);
	char* copy = (char*)dd_arena_alloc(a, text_len + 1, 1);
	if (!copy)
	{
		return;
	}
	size_t n = 0;
	for (size_t i = 0; i < text_len; i++)
	{
		if (text[i] == '[')
		{
			const char* close = strchr(text + i, ']');
			if (!close)
			{
				break;
			}
			i = (size_t)(close - text);
			continue;
		}
		copy[n++] = text[i];
	}
	copy[n] = 0;

	const char* value = wv_trim_lower(a, copy);
	if (!value[0] || wv_eq(value, "none"))
	{
		return;
	}

	const wv_strs tokens = wv_split_c(a, value, ' ');
	for (uint32_t t = 0; t < tokens.len; t++)
	{
		const char* token = tokens.p[t];
		if (!token[0])
		{
			continue;
		}
		if (wv_starts_cs(token, "repeat("))
		{
			const size_t close = wv_find_last_of(token, ')');
			const char* inner = wv_substr(a, token, 7, close == WV_NPOS ? WV_NPOS : close - 7);
			const size_t comma = wv_find_c(inner, ',', 0);
			if (comma == WV_NPOS)
			{
				continue;
			}
			/* auto-fill and auto-fit repeat as often as fits; once is the nearest without measuring. */
			int count = wv_stoi(wv_substr(a, inner, 0, comma), 1);
			count = count < 1 ? 1 : count > 1000 ? 1000 : count;
			track_sizes repeated = {0};
			parse_track_list(a, inner + comma + 1, &repeated);
			for (int i = 0; i < count; ++i)
			{
				for (uint32_t r = 0; r < repeated.len; r++)
				{
					(void)WV_PUSH(a, out, repeated.p[r]);
				}
			}
		}
		else
		{
			(void)WV_PUSH(a, out, parse_track_size(a, token));
		}
	}
}

/* The index of the area named by [name, name + name_len), or -1. */
static int find_area(const grid_areas* areas, const char* name, size_t name_len)
{
	for (uint32_t i = 0; i < areas->len; i++)
	{
		if (strlen(areas->p[i].name) == name_len && memcmp(areas->p[i].name, name, name_len) == 0)
		{
			return (int)i;
		}
	}
	return -1;
}

/* "'a a' 'b c'": each named area's rectangle, and the rows and columns the strings span. A push the arena refuses
   leaves a->failed set, which layout_grid_items reports. */
static void parse_areas(dd_arena* a, const char* text, grid_areas* areas, int* rows, int* columns)
{
	*rows = 0;
	*columns = 0;
	if (!text[0] || wv_eq(text, "none"))
	{
		return;
	}

	size_t pos = 0;
	while ((pos = wv_find_first_of(text, "\"'", pos)) != WV_NPOS)
	{
		const char quote = text[pos];
		const size_t end = wv_find_c(text, quote, pos + 1);
		if (end == WV_NPOS)
		{
			break;
		}
		const wv_strs names = wv_split_c(a, wv_substr(a, text, pos + 1, end - pos - 1), ' ');
		int column = 0;
		for (uint32_t i = 0; i < names.len; i++)
		{
			const char* name = names.p[i];
			if (!name[0])
			{
				continue;
			}
			if (wv_find_first_not_of(name, ".", 0) != WV_NPOS)
			{
				const int found = find_area(areas, name, strlen(name));
				if (found < 0)
				{
					const grid_area added = {name, {*rows, *rows + 1, column, column + 1}};
					(void)WV_PUSH(a, areas, added);
				}
				else
				{
					grid_rect* r = &areas->p[found].rect;
					r->row_start = wv_min(r->row_start, *rows);
					r->row_end = wv_max(r->row_end, *rows + 1);
					r->column_start = wv_min(r->column_start, column);
					r->column_end = wv_max(r->column_end, column + 1);
				}
			}
			++column;
		}
		*columns = wv_max(*columns, column);
		++*rows;
		pos = end + 1;
	}
}

static bool named_line(const grid_areas* areas, bool rows, const char* name, bool is_start, int* line)
{
	size_t key_len = strlen(name);
	bool want_start = is_start;
	if (wv_ends_with(name, "-start"))
	{
		key_len -= 6;
		want_start = true;
	}
	else if (wv_ends_with(name, "-end"))
	{
		key_len -= 4;
		want_start = false;
	}
	const int found = find_area(areas, name, key_len);
	if (found < 0)
	{
		return false;
	}
	const grid_rect* r = &areas->p[found].rect;
	*line = rows ? (want_start ? r->row_start : r->row_end) : (want_start ? r->column_start : r->column_end);
	return true;
}

static bool definite_line(const grid_line* edge, bool is_start, int explicit_tracks, const grid_areas* areas, bool rows,
                          int* line)
{
	switch (edge->type)
	{
	case GRID_LINE_NUMBER:
		*line = edge->number > 0 ? edge->number - 1 : wv_max(0, explicit_tracks + 1 + edge->number);
		return true;
	case GRID_LINE_NAME: return named_line(areas, rows, edge->name, is_start, line);
	case GRID_LINE_AUTO:
	case GRID_LINE_SPAN: return false;
	}
	return false;
}

/* Resolves one axis of a placement to a start and end line, or to a span to auto-place. */
static bool resolve_axis(const grid_line* start, const grid_line* end, int explicit_tracks, const grid_areas* areas,
                         bool rows, int* out_start, int* out_end, int* span)
{
	int s = 0;
	int e = 0;
	const bool has_start = definite_line(start, true, explicit_tracks, areas, rows, &s);
	const bool has_end = definite_line(end, false, explicit_tracks, areas, rows, &e);
	const int start_span = start->type == GRID_LINE_SPAN ? start->number : 1;
	const int end_span = end->type == GRID_LINE_SPAN ? end->number : 1;
	*span = wv_max(start_span, end_span);

	if (has_start && has_end)
	{
		if (e < s)
		{
			const int t = s;
			s = e;
			e = t;
		}
		if (e == s)
		{
			e = s + 1;
		}
	}
	else if (has_start)
	{
		e = s + end_span;
	}
	else if (has_end)
	{
		s = wv_max(0, e - start_span);
		if (e <= s)
		{
			e = s + 1;
		}
	}
	else
	{
		return false;
	}

	*out_start = s;
	*out_end = e;
	return true;
}

/* Cells already taken, growing by rows as items are placed. */
typedef struct occupancy
{
	dd_arena* arena;
	bool* cells;
	int rows;
	int cap_rows;
	int columns;
} occupancy;

static bool occupancy_is_free(const occupancy* o, int row, int column, int rows, int columns)
{
	if (column + columns > o->columns)
	{
		return false;
	}
	for (int r = row; r < row + rows; ++r)
	{
		if (r >= o->rows)
		{
			return true;
		}
		for (int c = column; c < column + columns; ++c)
		{
			if (o->cells[(size_t)r * (size_t)o->columns + (size_t)c])
			{
				return false;
			}
		}
	}
	return true;
}

static bool occupancy_take(occupancy* o, const grid_rect* area)
{
	if (area->row_end > o->cap_rows)
	{
		const int cap = wv_max(area->row_end, o->cap_rows * 2);
		bool* cells = (bool*)dd_arena_array(o->arena, (size_t)cap * (size_t)o->columns, sizeof(bool), 1);
		if (!cells)
		{
			return false;
		}
		if (o->rows)
		{
			memcpy(cells, o->cells, (size_t)o->rows * (size_t)o->columns * sizeof(bool));
		}
		o->cells = cells;
		o->cap_rows = cap;
	}
	while (o->rows < area->row_end)
	{
		memset(o->cells + (size_t)o->rows * (size_t)o->columns, 0, (size_t)o->columns * sizeof(bool));
		o->rows++;
	}
	for (int r = area->row_start; r < area->row_end; ++r)
	{
		for (int c = area->column_start; c < area->column_end && c < o->columns; ++c)
		{
			o->cells[(size_t)r * (size_t)o->columns + (size_t)c] = true;
		}
	}
	return true;
}

/* Sizes tracks to fit what lies in them and share the free space, as the CSS Grid track sizing algorithm does:
   intrinsic minimums, growth up to their limits, the rest to the fr tracks, else stretched autos. False when the
   arena refused the scratch it needs: the tracks are then positioned unsized. */
static bool size_tracks(dd_arena* a, grid_track* tracks, int count, int available, bool definite, int gap)
{
	if (!count)
	{
		return true;
	}
	const int gaps = gap * (count - 1);
	const dd_arena_mark mark = dd_arena_save(a);
	int* picked = (int*)dd_arena_array(a, (size_t)count, sizeof(int), sizeof(int));
	bool* inflexible = (bool*)dd_arena_array(a, (size_t)count, sizeof(bool), 1);
	const bool allocated = picked && inflexible;

	if (definite && allocated)
	{
		int used = gaps;
		for (int i = 0; i < count; i++)
		{
			used += tracks[i].base;
		}
		int free_space = available - used;

		/* The tracks with room below their limit grow, equally, until free space or room runs out. */
		while (free_space > 0)
		{
			int growable = 0;
			for (int i = 0; i < count; i++)
			{
				if (!track_is_flexible(&tracks[i]) && (tracks[i].limit < 0 || tracks[i].base < tracks[i].limit))
				{
					picked[growable++] = i;
				}
			}
			if (!growable)
			{
				break;
			}
			const int share = wv_max(1, free_space / growable);
			int given = 0;
			for (int k = 0; k < growable; k++)
			{
				grid_track* track = &tracks[picked[k]];
				if (free_space - given <= 0)
				{
					break;
				}
				const int room = track->limit < 0 ? share : wv_min(share, track->limit - track->base);
				const int add = wv_min(room, free_space - given);
				track->base += add;
				given += add;
			}
			if (given == 0)
			{
				break;
			}
			free_space -= given;
		}

		float total_fr = 0;
		for (int i = 0; i < count; i++)
		{
			if (track_is_flexible(&tracks[i]))
			{
				total_fr += tracks[i].size.max.fr;
			}
		}

		if (total_fr > 0 && free_space > 0)
		{
			/* A track whose base already exceeds its share keeps its base and leaves the sharing. */
			int leftover = free_space;
			for (int i = 0; i < count; i++)
			{
				if (track_is_flexible(&tracks[i]))
				{
					leftover += tracks[i].base;
				}
			}
			float fr_size = 0;
			for (int pass = 0; pass < count; ++pass)
			{
				float share_fr = 0;
				int share_space = leftover;
				for (int i = 0; i < count; ++i)
				{
					if (!track_is_flexible(&tracks[i]))
					{
						continue;
					}
					if (inflexible[i])
					{
						share_space -= tracks[i].base;
					}
					else
					{
						share_fr += tracks[i].size.max.fr;
					}
				}
				fr_size = share_fr > 0 ? (float)wv_max(0, share_space) / (share_fr > 1.0f ? share_fr : 1.0f) : 0;
				bool changed = false;
				for (int i = 0; i < count; ++i)
				{
					if (track_is_flexible(&tracks[i]) && !inflexible[i] &&
					    (float)tracks[i].base > fr_size * tracks[i].size.max.fr)
					{
						inflexible[i] = true;
						changed = true;
					}
				}
				if (!changed)
				{
					break;
				}
			}
			for (int i = 0; i < count; ++i)
			{
				if (track_is_flexible(&tracks[i]) && !inflexible[i])
				{
					tracks[i].base = wv_max(tracks[i].base, wv_round_f(fr_size * tracks[i].size.max.fr));
				}
			}
		}
		else if (total_fr <= 0 && free_space > 0)
		{
			/* With no fr track the auto tracks stretch to fill the container. */
			int autos = 0;
			for (int i = 0; i < count; i++)
			{
				if (tracks[i].size.max.kind == BREADTH_AUTO)
				{
					picked[autos++] = i;
				}
			}
			for (int k = 0; k < autos; ++k)
			{
				tracks[picked[k]].base += free_space / autos + (k < free_space % autos ? 1 : 0);
			}
		}
	}
	else if (!definite)
	{
		/* An indefinite axis: each track at its limit, the fr tracks at the size their content asks of one fr. */
		float fr_size = 0;
		for (int i = 0; i < count; i++)
		{
			if (track_is_flexible(&tracks[i]) && tracks[i].size.max.fr > 0)
			{
				const float s = (float)tracks[i].base / tracks[i].size.max.fr;
				fr_size = s > fr_size ? s : fr_size;
			}
		}
		for (int i = 0; i < count; i++)
		{
			if (track_is_flexible(&tracks[i]))
			{
				tracks[i].base = wv_max(tracks[i].base, wv_round_f(fr_size * tracks[i].size.max.fr));
			}
			else if (tracks[i].limit > tracks[i].base)
			{
				tracks[i].base = tracks[i].limit;
			}
		}
	}
	dd_arena_restore(a, mark);

	int position = 0;
	for (int i = 0; i < count; i++)
	{
		tracks[i].position = position;
		position += tracks[i].base + gap;
	}
	return allocated;
}

static int tracks_extent(const grid_track* tracks, int count)
{
	if (!count)
	{
		return 0;
	}
	return tracks[count - 1].position + tracks[count - 1].base - tracks[0].position;
}

static int span_extent(const grid_track* tracks, int count, int start, int end)
{
	if (start >= end || end > count)
	{
		return 0;
	}
	return tracks[end - 1].position + tracks[end - 1].base - tracks[start].position;
}

static grid_track* make_tracks(dd_arena* a, const track_sizes* sizes, const track_sizes* implicit, int count)
{
	grid_track* tracks = (grid_track*)dd_arena_array(a, (size_t)count, sizeof(grid_track), 8);
	if (!tracks)
	{
		return NULL;
	}
	memset(tracks, 0, (size_t)count * sizeof(grid_track));
	for (int i = 0; i < count; ++i)
	{
		if (i < (int)sizes->len)
		{
			tracks[i].size = sizes->p[i];
		}
		else if (implicit->len)
		{
			tracks[i].size = implicit->p[((uint32_t)i - sizes->len) % implicit->len];
		}
	}
	return tracks;
}

/* A track's fixed breadth, against the container's size on that axis. */
static bool resolve_breadth(const wv_box* b, const track_breadth* breadth, int base, int* out)
{
	if (breadth->kind != BREADTH_LENGTH)
	{
		return false;
	}
	if (wv_length_has_percent(&breadth->length) && base <= 0)
	{
		return false;
	}
	wv_length length = breadth->length;
	*out = wv_max(0, wv_doc_cvt_units(b->doc, &length, b->css->font_size, base));
	return true;
}

static void init_tracks(const wv_box* b, grid_track* tracks, int count, int base)
{
	for (int i = 0; i < count; i++)
	{
		grid_track* track = &tracks[i];
		int min = 0;
		int max = 0;
		const bool has_min = resolve_breadth(b, &track->size.min, base, &min);
		const bool has_max = resolve_breadth(b, &track->size.max, base, &max);
		track->base = has_min ? min : 0;
		track->limit = track_is_flexible(track) ? track->base : has_max ? wv_max(max, track->base) : track->base;
	}
}

typedef struct placement
{
	bool row_definite;
	bool column_definite;
	int row_span;
	int column_span;
} placement;

static int gap_of(const wv_length* gap, int base)
{
	return wv_length_is_predefined(gap) ? 0 : wv_max(0, wv_length_calc_percent(gap, base));
}

static int layout_grid_items(wv_box* b, int content_width, dd_arena* a, bool* incomplete)
{
	const wv_computed* cs = b->css;

	int definite_height = 0;
	const bool height_definite = wv_box_get_predefined_height(b, &definite_height) && definite_height > 0;
	const int column_gap = gap_of(&cs->column_gap, content_width);
	const int row_gap = gap_of(&cs->row_gap, height_definite ? definite_height : 0);

	int area_rows = 0;
	int area_columns = 0;
	grid_areas areas = {0};
	parse_areas(a, or_empty(cs->grid_template_areas), &areas, &area_rows, &area_columns);
	track_sizes column_sizes = {0};
	track_sizes row_sizes = {0};
	track_sizes auto_columns = {0};
	track_sizes auto_rows = {0};
	parse_track_list(a, or_empty(cs->grid_template_columns), &column_sizes);
	parse_track_list(a, or_empty(cs->grid_template_rows), &row_sizes);
	parse_track_list(a, or_empty(cs->grid_auto_columns), &auto_columns);
	parse_track_list(a, or_empty(cs->grid_auto_rows), &auto_rows);
	/* A refused push, copy or string in the parses above leaves a->failed set. */
	if (a->failed)
	{
		*incomplete = true;
	}
	const int explicit_columns = wv_max((int)column_sizes.len, area_columns);
	const int explicit_rows = wv_max((int)row_sizes.len, area_rows);

	/* The items: the in-flow children. Text runs and positioned children take no cell. */
	grid_item* items = (grid_item*)dd_arena_array(a, b->children.len + 1u, sizeof(grid_item), 8);
	placement* placements = (placement*)dd_arena_array(a, b->children.len + 1u, sizeof(placement), 4);
	if (!items || !placements)
	{
		*incomplete = true;
		b->pos.height = 0;
		return 0;
	}
	int count = 0;
	for (uint32_t c = 0; c < b->children.len; c++)
	{
		wv_box* child = b->children.p[c];
		if (wv_box_is_text(child) || wv_box_display(child) == WV_DISPLAY_NONE || child->skip)
		{
			continue;
		}
		const wv_element_position position = wv_box_position(child, NULL);
		if (position == WV_ELEMENT_POSITION_ABSOLUTE || position == WV_ELEMENT_POSITION_FIXED)
		{
			(void)wv_box_render(child, 0, 0, content_width, false);
			continue;
		}
		memset(&items[count], 0, sizeof items[count]);
		items[count].el = child;
		items[count].min_content = -1;
		items[count].max_content = -1;
		count++;
	}

	/* Definite placements first; the columns grow to hold any placed outside the explicit grid. */
	int columns = wv_max(1, explicit_columns);
	for (int i = 0; i < count; ++i)
	{
		const wv_computed* item_style = items[i].el->css;
		const grid_line row_start = parse_line(a, item_style->grid_row_start);
		const grid_line row_end = parse_line(a, item_style->grid_row_end);
		const grid_line column_start = parse_line(a, item_style->grid_column_start);
		const grid_line column_end = parse_line(a, item_style->grid_column_end);
		placement* p = &placements[i];
		grid_rect* area = &items[i].area;
		memset(p, 0, sizeof *p);
		p->row_definite = resolve_axis(&row_start, &row_end, explicit_rows, &areas, true, &area->row_start,
		                               &area->row_end, &p->row_span);
		p->column_definite = resolve_axis(&column_start, &column_end, explicit_columns, &areas, false,
		                                  &area->column_start, &area->column_end, &p->column_span);
		columns = wv_max(columns, p->column_definite ? area->column_end : p->column_span);
	}

	if (a->failed)
	{
		*incomplete = true;
	}
	occupancy cells = {a, NULL, 0, 0, columns};
	for (int i = 0; i < count; ++i)
	{
		if (placements[i].row_definite && placements[i].column_definite)
		{
			if (!occupancy_take(&cells, &items[i].area))
			{
				*incomplete = true;
			}
		}
	}

	/* Items locked to a row take the first columns free in it. */
	for (int i = 0; i < count; ++i)
	{
		const placement* p = &placements[i];
		if (!p->row_definite || p->column_definite)
		{
			continue;
		}
		grid_rect* area = &items[i].area;
		int column = 0;
		while (column + p->column_span < columns &&
		       !occupancy_is_free(&cells, area->row_start, column, area->row_end - area->row_start, p->column_span))
		{
			++column;
		}
		area->column_start = column;
		area->column_end = column + p->column_span;
		if (!occupancy_take(&cells, area))
		{
			*incomplete = true;
		}
	}

	/* The rest flow in row order from a cursor, as grid-auto-flow: row places them. */
	int cursor_row = 0;
	int cursor_column = 0;
	for (int i = 0; i < count; ++i)
	{
		const placement* p = &placements[i];
		if (p->row_definite)
		{
			continue;
		}
		grid_rect* area = &items[i].area;
		if (p->column_definite)
		{
			if (area->column_start < cursor_column)
			{
				++cursor_row;
			}
			int row = cursor_row;
			while (
				!occupancy_is_free(&cells, row, area->column_start, p->row_span, area->column_end - area->column_start))
			{
				++row;
			}
			area->row_start = row;
			area->row_end = row + p->row_span;
			cursor_row = row;
			cursor_column = area->column_end;
		}
		else
		{
			int row = cursor_row;
			int column = cursor_column;
			for (;;)
			{
				if (column + p->column_span > columns)
				{
					++row;
					column = 0;
					continue;
				}
				if (occupancy_is_free(&cells, row, column, p->row_span, p->column_span))
				{
					break;
				}
				++column;
			}
			area->row_start = row;
			area->row_end = row + p->row_span;
			area->column_start = column;
			area->column_end = column + p->column_span;
			cursor_row = row;
			cursor_column = area->column_end;
		}
		if (!occupancy_take(&cells, area))
		{
			*incomplete = true;
		}
	}

	int rows = wv_max(1, explicit_rows);
	for (int i = 0; i < count; i++)
	{
		rows = wv_max(rows, items[i].area.row_end);
	}

	grid_track* column_tracks = make_tracks(a, &column_sizes, &auto_columns, columns);
	grid_track* row_tracks = make_tracks(a, &row_sizes, &auto_rows, rows);
	if (!column_tracks || !row_tracks)
	{
		*incomplete = true;
		b->pos.height = 0;
		return 0;
	}

	/* Columns: the min- and max-content of the items in intrinsic tracks set their bases and limits. */
	init_tracks(b, column_tracks, columns, content_width);
	for (int i = 0; i < count; i++)
	{
		grid_item* item = &items[i];
		const int start = item->area.column_start;
		const int end = wv_min(item->area.column_end, columns);
		bool intrinsic = false;
		for (int c = start; c < end; ++c)
		{
			intrinsic = intrinsic || track_is_intrinsic(&column_tracks[c]);
		}
		if (!intrinsic || end <= start)
		{
			continue;
		}
		if (item->min_content < 0)
		{
			item->min_content = wv_box_measure(item->el, 1);
			item->max_content = wv_max(item->min_content,
			                           wv_box_render(item->el, 0, 0, wv_max(1, content_width), false));
		}
		if (end - start == 1)
		{
			grid_track* track = &column_tracks[start];
			const track_size* size = &track->size;
			if (breadth_is_intrinsic(size->min.kind))
			{
				track->base = wv_max(track->base,
				                     size->min.kind == BREADTH_MAX_CONTENT ? item->max_content : item->min_content);
			}
			if (size->max.kind == BREADTH_AUTO || size->max.kind == BREADTH_MAX_CONTENT)
			{
				track->limit = wv_max(track->limit, item->max_content);
			}
			else if (size->max.kind == BREADTH_MIN_CONTENT)
			{
				track->limit = wv_max(track->limit, item->min_content);
			}
			track->limit = wv_max(track->limit, track->base);
		}
	}
	for (int i = 0; i < count; i++)
	{
		const grid_item* item = &items[i];
		const int start = item->area.column_start;
		const int end = wv_min(item->area.column_end, columns);
		if (end - start <= 1 || item->min_content < 0)
		{
			continue;
		}
		int spanned = column_gap * (end - start - 1);
		for (int c = start; c < end; ++c)
		{
			spanned += column_tracks[c].base;
		}
		const int deficit = item->min_content - spanned;
		if (deficit <= 0)
		{
			continue;
		}
		int intrinsic = 0;
		for (int c = start; c < end; ++c)
		{
			intrinsic += track_is_intrinsic(&column_tracks[c]) ? 1 : 0;
		}
		int k = 0;
		for (int c = start; c < end; ++c)
		{
			if (!track_is_intrinsic(&column_tracks[c]))
			{
				continue;
			}
			column_tracks[c].base += deficit / intrinsic + (k < deficit % intrinsic ? 1 : 0);
			column_tracks[c].limit = wv_max(column_tracks[c].limit, column_tracks[c].base);
			k++;
		}
	}
	if (!size_tracks(a, column_tracks, columns, content_width, true, column_gap))
	{
		*incomplete = true;
	}

	/* Rows: each item laid out once at the width of its columns; its height sizes the intrinsic rows it spans. */
	init_tracks(b, row_tracks, rows, height_definite ? definite_height : 0);
	for (int i = 0; i < count; i++)
	{
		const grid_item* item = &items[i];
		const int width = wv_max(0, span_extent(column_tracks, columns, item->area.column_start,
		                                        wv_min(item->area.column_end, columns)));
		/* Measuring left the item laid out at the container's width; it need not be laid out at it again. */
		if (!(item->max_content >= 0 && width == wv_max(1, content_width)))
		{
			(void)wv_box_render(item->el, 0, 0, width, false);
		}
		const int height = wv_box_height(item->el);
		const int start = item->area.row_start;
		const int end = item->area.row_end;
		if (end - start == 1)
		{
			grid_track* track = &row_tracks[start];
			if (track_is_intrinsic(track) || track_is_flexible(track))
			{
				track->base = wv_max(track->base, height);
				track->limit = wv_max(track->limit, track->base);
			}
		}
	}
	for (int i = 0; i < count; i++)
	{
		const grid_item* item = &items[i];
		const int start = item->area.row_start;
		const int end = item->area.row_end;
		if (end - start <= 1)
		{
			continue;
		}
		int spanned = row_gap * (end - start - 1);
		for (int r = start; r < end; ++r)
		{
			spanned += row_tracks[r].base;
		}
		const int deficit = wv_box_height(item->el) - spanned;
		if (deficit <= 0)
		{
			continue;
		}
		grid_track* target = &row_tracks[end - 1];
		for (int r = end - 1; r >= start; --r)
		{
			if (track_is_intrinsic(&row_tracks[r]) || track_is_flexible(&row_tracks[r]))
			{
				target = &row_tracks[r];
				break;
			}
		}
		target->base += deficit;
		target->limit = wv_max(target->limit, target->base);
	}
	if (!size_tracks(a, row_tracks, rows, definite_height, height_definite, row_gap))
	{
		*incomplete = true;
	}

	/* Each item, laid out at its columns' width above, moves to its area and stretches to the area's height unless
	   it has a height of its own. Its content is placed relative to it, so nothing is laid out again. */
	for (int i = 0; i < count; i++)
	{
		const grid_item* item = &items[i];
		wv_box* el = item->el;
		const int x = column_tracks[item->area.column_start].position;
		const int y = row_tracks[item->area.row_start].position;
		const int height = span_extent(row_tracks, rows, item->area.row_start, item->area.row_end);

		el->pos.x += x;
		el->pos.y += y;

		const wv_flex_align_items align = el->css->align_self;
		const int room = height - wv_box_height(el);
		if (align == WV_FLEX_ALIGN_ITEMS_STRETCH && wv_length_is_predefined(&el->css->height))
		{
			if (room > 0)
			{
				el->pos.height += room;
			}
		}
		else if (room > 0 && (align == WV_FLEX_ALIGN_ITEMS_CENTER || align == WV_FLEX_ALIGN_ITEMS_FLEX_END))
		{
			el->pos.y += align == WV_FLEX_ALIGN_ITEMS_CENTER ? room / 2 : room;
		}
	}

	b->pos.height = tracks_extent(row_tracks, rows);
	return tracks_extent(column_tracks, columns);
}

int wv_box_layout_grid(wv_box* b, int content_width)
{
	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	bool incomplete = false;
	const int width = layout_grid_items(b, content_width, scratch, &incomplete);
	if (incomplete && b->doc->view.diagnostic != NULL)
	{
		b->doc->view.diagnostic(b->doc->view.ctx, (dd_string)DD_STR("Grid layout is incomplete: out of memory."));
	}
	dd_arena_restore(scratch, mark);
	return width;
}
