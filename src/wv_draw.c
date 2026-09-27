/* wv_draw.c - Draws a page's display list through a wv_device: rectangles with rounded corners, borders, gradients,
   tiled pictures, text and list markers. */

#include "wv_internal.h"

/* ---- Gradients --------------------------------------------------------------------------------------------- */

static double angle_of(const char* text, double unit)
{
	size_t pos = 0;
	float value = 0.0f;
	(void)wv_css_scan_number(text, strlen(text), &pos, &value);
	return fmod((double)value * unit, 6.283185307179586);
}

/* The direction a gradient's first argument gives; false where that is a colour already. */
static bool gradient_direction(dd_arena* a, const char* arg, wv_gradient* g)
{
	const wv_strs words = wv_split_c(a, arg, ' ');
	const char* first = words.len ? words.p[0] : wv_empty;
	if (wv_ieq(first, "to"))
	{
		g->dx = 0.0;
		g->dy = 0.0;
		for (uint32_t i = 1; i < words.len; i++)
		{
			g->dx += wv_ieq(words.p[i], "right") ? 1.0 : wv_ieq(words.p[i], "left") ? -1.0 : 0.0;
			g->dy += wv_ieq(words.p[i], "bottom") ? 1.0 : wv_ieq(words.p[i], "top") ? -1.0 : 0.0;
		}
		g->to_corner = g->dx != 0.0 && g->dy != 0.0;
		return true;
	}
	static const struct
	{
		const char* name;
		double radians;
	} units[] = {{"deg", 0.017453292519943295},
	             {"grad", 0.015707963267948967},
	             {"rad", 1.0},
	             {"turn", 6.283185307179586}};
	const size_t len = strlen(first);
	for (size_t i = 0; i < sizeof units / sizeof units[0]; i++)
	{
		const size_t suffix = strlen(units[i].name);
		if (len > suffix && !wv_starts(first, "#") && wv_ieq(first + len - suffix, units[i].name))
		{
			const double angle = angle_of(first, units[i].radians);
			g->dx = sin(angle);
			g->dy = -cos(angle);
			return true;
		}
	}
	return wv_ieq(first, "in") || wv_eq(first, "0");
}

static void gradient_stop(wv_gradient* g, wv_document* doc, const char* arg, wv_color current, int font_size)
{
	dd_arena* a = &doc->scratch;
	const wv_strs words = wv_split_c(a, arg, ' ');
	wv_gradient_stop stop = {0};
	bool coloured = false;
	int placed = 0;
	for (uint32_t i = 0; i < words.len; i++)
	{
		const char* word = words.p[i];
		if (wv_ieq(word, "currentcolor") || wv_is_color(word))
		{
			stop.color = wv_ieq(word, "currentcolor") ? current : wv_color_from_string(word);
			coloured = true;
		}
	}
	for (uint32_t i = 0; coloured && i < words.len && placed < 2; i++)
	{
		const char* word = words.p[i];
		if (wv_ieq(word, "currentcolor") || wv_is_color(word))
		{
			continue;
		}
		wv_length at = {0};
		wv_length_from_string(&at, word, wv_empty, 0);
		if (wv_length_is_predefined(&at))
		{
			continue;
		}
		stop.placed = true;
		stop.in_px = !wv_length_has_percent(&at);
		stop.at = stop.in_px ? wv_doc_cvt_units(doc, &at, font_size, 0) : wv_length_calc_percent(&at, 10000) / 10000.0;
		if (g->count < WV_GRADIENT_STOPS)
		{
			g->stops[g->count++] = stop;
		}
		placed++;
	}
	if (coloured && !placed && g->count < WV_GRADIENT_STOPS)
	{
		g->stops[g->count++] = stop;
	}
}

const wv_gradient* wv_gradient_parse(wv_document* doc, const char* text, wv_color current, int font_size)
{
	dd_arena* scratch = &doc->scratch;
	if (!wv_contains(text, "linear-gradient("))
	{
		return NULL;
	}
	const wv_strs layers = wv_split_c(scratch, text, ',');
	bool below_picture = false;
	for (uint32_t l = 0; l < layers.len; l++)
	{
		const char* layer = layers.p[l];
		const bool repeating = wv_starts(layer, "repeating-linear-gradient(");
		below_picture = below_picture || wv_starts(layer, "url(");
		if (!repeating && !wv_starts(layer, "linear-gradient("))
		{
			continue;
		}
		const size_t open = wv_find_c(layer, '(', 0);
		const size_t close = strlen(layer) - 1;
		if (layer[close] != ')')
		{
			return NULL;
		}
		wv_gradient g = {0};
		g.dy = 1.0;
		g.repeating = repeating;
		g.below_picture = below_picture;
		const wv_strs args = wv_split_c(scratch, wv_strndup(scratch, layer + open + 1, close - open - 1), ',');
		for (uint32_t i = 0; i < args.len; i++)
		{
			if (i > 0 || !gradient_direction(scratch, args.p[i], &g))
			{
				gradient_stop(&g, doc, args.p[i], current, font_size);
			}
		}
		wv_gradient* made = g.count ? (wv_gradient*)dd_arena_alloc(&doc->styles, sizeof *made, _Alignof(wv_gradient))
		                            : NULL;
		if (made)
		{
			*made = g;
		}
		return made;
	}
	return NULL;
}

/* Every stop's place along a gradient line `length` long, 0 to 1: one with none is spaced between its neighbours, and
   none comes before the one ahead of it. */
static void place_stops(wv_gradient* g, double length)
{
	double least = 0.0;
	for (int i = 0; i < g->count; i++)
	{
		wv_gradient_stop* stop = &g->stops[i];
		if (!stop->placed && i > 0 && i + 1 < g->count)
		{
			continue;
		}
		double at = !stop->placed ? (i ? 1.0 : 0.0) : stop->in_px ? stop->at / length : stop->at;
		at = i && at < least ? least : at;
		stop->at = at;
		stop->placed = true;
		least = at;
	}
	for (int i = 1; i + 1 < g->count; i++)
	{
		if (g->stops[i].placed)
		{
			continue;
		}
		int next = i;
		while (!g->stops[next].placed)
		{
			next++;
		}
		const double from = g->stops[i - 1].at;
		g->stops[i].at = from + (g->stops[next].at - from) / (next - i + 1);
		g->stops[i].placed = true;
	}
}

static uint8_t channel(double v)
{
	return (uint8_t)(v <= 0.0 ? 0.0 : v >= 255.0 ? 255.0 : v + 0.5);
}

static wv_color gradient_color(const wv_gradient* g, double t)
{
	const wv_gradient_stop* first = &g->stops[0];
	const wv_gradient_stop* last = &g->stops[g->count - 1];
	const double span = last->at - first->at;
	if (g->repeating && span > 0.0)
	{
		const double turns = (t - first->at) / span;
		t = first->at + (turns - floor(turns)) * span;
	}
	if (t <= first->at)
	{
		return first->color;
	}
	for (int i = 1; i < g->count; i++)
	{
		const wv_gradient_stop* a = &g->stops[i - 1];
		const wv_gradient_stop* b = &g->stops[i];
		if (t >= b->at)
		{
			continue;
		}
		/* Mixed premultiplied, so a colour fades to transparent without passing through its black. */
		const double part = (t - a->at) / (b->at - a->at);
		const double wa = a->color.alpha * (1.0 - part);
		const double wb = b->color.alpha * part;
		const double alpha = wa + wb;
		wv_color c = b->color;
		c.alpha = channel(alpha);
		if (alpha > 0.0)
		{
			c.red = channel((a->color.red * wa + b->color.red * wb) / alpha);
			c.green = channel((a->color.green * wa + b->color.green * wb) / alpha);
			c.blue = channel((a->color.blue * wa + b->color.blue * wb) / alpha);
		}
		return c;
	}
	return last->color;
}

/* ---- Rounded boxes ----------------------------------------------------------------------------------------- */

typedef struct corner
{
	double x;
	double y;
} corner;

enum
{
	TOP_LEFT,
	TOP_RIGHT,
	BOTTOM_RIGHT,
	BOTTOM_LEFT,
	CORNERS
};

typedef struct shape
{
	wv_pos box;
	corner corners[CORNERS];
	bool round;
} shape;

static double radius_of(const wv_length* l, int side)
{
	return wv_length_is_predefined(l) ? 0.0 : (double)wv_length_size(l, side);
}

static double shrink_to(double sum, double side, double scale)
{
	return sum > side && side / sum < scale ? side / sum : scale;
}

static shape shape_of(wv_pos box, const wv_border_radius* radius)
{
	shape s = {box, {{0.0, 0.0}}, false};
	if (box.width <= 0 || box.height <= 0)
	{
		return s;
	}
	const wv_length* across[CORNERS] = {&radius->top_left_x, &radius->top_right_x, &radius->bottom_right_x,
	                                    &radius->bottom_left_x};
	const wv_length* down[CORNERS] = {&radius->top_left_y, &radius->top_right_y, &radius->bottom_right_y,
	                                  &radius->bottom_left_y};
	corner* c = s.corners;
	for (int i = 0; i < CORNERS; i++)
	{
		c[i].x = radius_of(across[i], box.width);
		c[i].y = radius_of(down[i], box.height);
		if (c[i].x <= 0.0 || c[i].y <= 0.0)
		{
			c[i].x = c[i].y = 0.0;
		}
		s.round = s.round || c[i].x > 0.0;
	}
	/* Corners that would overlap all shrink alike. */
	double scale = 1.0;
	scale = shrink_to(c[TOP_LEFT].x + c[TOP_RIGHT].x, box.width, scale);
	scale = shrink_to(c[BOTTOM_LEFT].x + c[BOTTOM_RIGHT].x, box.width, scale);
	scale = shrink_to(c[TOP_LEFT].y + c[BOTTOM_LEFT].y, box.height, scale);
	scale = shrink_to(c[TOP_RIGHT].y + c[BOTTOM_RIGHT].y, box.height, scale);
	for (int i = 0; i < CORNERS; i++)
	{
		c[i].x *= scale;
		c[i].y *= scale;
	}
	return s;
}

/* The shape with its edges moved in: what is inside a border. */
static shape inset(shape s, int left, int top, int right, int bottom)
{
	const double x[CORNERS] = {left, right, right, left};
	const double y[CORNERS] = {top, top, bottom, bottom};
	s.box.x += left;
	s.box.y += top;
	s.box.width = wv_max(0, s.box.width - left - right);
	s.box.height = wv_max(0, s.box.height - top - bottom);
	for (int i = 0; i < CORNERS; i++)
	{
		corner* c = &s.corners[i];
		c->x -= x[i];
		c->y -= y[i];
		if (c->x <= 0.0 || c->y <= 0.0)
		{
			c->x = c->y = 0.0;
		}
	}
	return s;
}

typedef struct span
{
	double from;
	double to;
} span;

static double corner_inset(corner c, double depth)
{
	if (depth >= c.y)
	{
		return 0.0;
	}
	const double up = (c.y - depth) / c.y;
	return c.x * (1.0 - sqrt(1.0 - up * up));
}

/* What of the shape a horizontal line at y crosses. */
static span span_at(const shape* s, double y)
{
	const double below_top = y - s->box.y;
	const double above_bottom = (double)s->box.y + s->box.height - y;
	span at = {s->box.x, s->box.x};
	if (below_top <= 0.0 || above_bottom <= 0.0)
	{
		return at;
	}
	at.to += s->box.width;
	const double left = corner_inset(s->corners[TOP_LEFT], below_top);
	const double right = corner_inset(s->corners[TOP_RIGHT], below_top);
	at.from += left > 0.0 ? left : corner_inset(s->corners[BOTTOM_LEFT], above_bottom);
	at.to -= right > 0.0 ? right : corner_inset(s->corners[BOTTOM_RIGHT], above_bottom);
	return at;
}

static double covered(span s, int x)
{
	const double from = s.from > x ? s.from : x;
	const double to = s.to < x + 1.0 ? s.to : x + 1.0;
	return to > from ? to - from : 0.0;
}

enum
{
	SUBROWS = 4
};

static wv_pos common(wv_pos a, wv_pos b)
{
	const int x0 = wv_max(a.x, b.x);
	const int y0 = wv_max(a.y, b.y);
	const int64_t x1 = wv_min(wv_pos_right(a), wv_pos_right(b));
	const int64_t y1 = wv_min(wv_pos_bottom(a), wv_pos_bottom(b));
	const wv_pos both = {x0, y0, x1 > x0 ? (int)(x1 - x0) : 0, y1 > y0 ? (int)(y1 - y0) : 0};
	return both;
}

static wv_pos in_view(const wv_renderer* r, wv_pos area)
{
	return r->visible ? common(area, *r->visible) : area;
}

static void fill(const wv_renderer* r, int x, int y, int width, int height, wv_color color)
{
	if (width > 0 && height > 0 && color.alpha > 0)
	{
		const wv_pos at = {x, y, width, height};
		r->dc->fill_rect(r->dc->ctx, at, color);
	}
}

/* One row of pixels of the shape, less its hole: whole runs of a colour, the pixels an edge crosses at the share of
   them it covers. */
static void fill_row(const wv_renderer* r, const shape* s, const shape* hole, wv_pos area, int y, wv_color color)
{
	span outer[SUBROWS];
	span inner[SUBROWS] = {{0}};
	double edge_left = s->box.x;
	double edge_right = (double)s->box.x + s->box.width;
	for (int i = 0; i < SUBROWS; i++)
	{
		const double at = y + (i + 0.5) / SUBROWS;
		outer[i] = span_at(s, at);
		edge_left = outer[i].from > edge_left ? outer[i].from : edge_left;
		edge_right = outer[i].to < edge_right ? outer[i].to : edge_right;
		if (hole)
		{
			inner[i] = span_at(hole, at);
			edge_left = inner[i].from > edge_left ? inner[i].from : edge_left;
			edge_right = inner[i].to > inner[i].from && inner[i].to < edge_right ? inner[i].to : edge_right;
		}
	}
	/* Between the edges every pixel is alike. */
	const int middle_from = (int)ceil(edge_left);
	const int middle_to = (int)floor(edge_right);
	const int right = area.x + area.width;
	int run_from = area.x;
	int run_alpha = 0;
	for (int x = area.x; x < right;)
	{
		double part = 0.0;
		for (int i = 0; i < SUBROWS; i++)
		{
			part += covered(outer[i], x) - covered(inner[i], x);
		}
		const int alpha = (int)(color.alpha * part / SUBROWS + 0.5);
		if (alpha != run_alpha)
		{
			wv_color c = color;
			c.alpha = (uint8_t)run_alpha;
			fill(r, run_from, y, x - run_from, 1, c);
			run_from = x;
			run_alpha = alpha;
		}
		x = x >= middle_from && x < middle_to ? wv_min(middle_to, right) : x + 1;
	}
	wv_color c = color;
	c.alpha = (uint8_t)run_alpha;
	fill(r, run_from, y, right - run_from, 1, c);
}

/* Fills what of the shape is in the area, less its hole. */
static void fill_shape(const wv_renderer* r, const shape* s, const shape* hole, wv_pos area, wv_color color)
{
	area = common(in_view(r, area), s->box);
	if (area.width <= 0 || area.height <= 0)
	{
		return;
	}
	if (!s->round && !hole)
	{
		fill(r, area.x, area.y, area.width, area.height, color);
		return;
	}
	const corner* c = s->corners;
	int top = s->box.y + (int)ceil(fmax(c[TOP_LEFT].y, c[TOP_RIGHT].y));
	int bottom = s->box.y + s->box.height - (int)ceil(fmax(c[BOTTOM_LEFT].y, c[BOTTOM_RIGHT].y));
	if (hole)
	{
		top = wv_max(top, hole->box.y);
		bottom = wv_min(bottom, hole->box.y + hole->box.height);
	}
	const int end = area.y + area.height;
	for (int y = area.y; y < end;)
	{
		if (y < top || y >= bottom)
		{
			fill_row(r, s, hole, area, y, color);
			y++;
			continue;
		}
		const int rows = wv_min(bottom, end) - y;
		if (!hole)
		{
			fill(r, area.x, y, area.width, rows, color);
		}
		else
		{
			const int right = area.x + area.width;
			const int hole_right = hole->box.x + hole->box.width;
			const int from = wv_max(area.x, hole_right);
			fill(r, area.x, y, wv_min(right, hole->box.x) - area.x, rows, color);
			fill(r, from, y, right - from, rows, color);
		}
		y += rows;
	}
}

/* The most rectangles one gradient is made of. */
enum
{
	MAX_GRADIENT_CELLS = 4096
};

static int gradient_shades(const wv_gradient* g)
{
	int shades = 1;
	for (int i = 1; i < g->count; i++)
	{
		const wv_color a = g->stops[i - 1].color;
		const wv_color b = g->stops[i].color;
		const int most = wv_max(wv_max(abs(a.red - b.red), abs(a.green - b.green)),
		                        wv_max(abs(a.blue - b.blue), abs(a.alpha - b.alpha)));
		shades += wv_max(most, 8);
	}
	return wv_min(shades, 512);
}

/* The gradient over one tile, as cells of one colour: strips where it runs straight across or down. */
static void draw_gradient(const wv_renderer* r, const wv_gradient* source, const shape* s, wv_pos tile, wv_pos area)
{
	wv_gradient g = *source;
	if (g.to_corner)
	{
		/* Turned so that the half-way line runs through the other two corners. */
		const double diagonal = hypot(tile.width, tile.height);
		g.dx *= tile.height / diagonal;
		g.dy *= tile.width / diagonal;
	}
	const double run_x = fabs(tile.width * g.dx);
	const double run_y = fabs(tile.height * g.dy);
	const double length = run_x + run_y;
	if (!(length > 0.0))
	{
		return;
	}
	place_stops(&g, length);
	const double last = g.stops[g.count - 1].at - g.stops[0].at;
	const double repeats = g.repeating && last > 0.0 ? wv_clamp((int)(1.0 / fmax(last, 0.002)), 1, 512) : 1.0;
	const double shades = gradient_shades(&g) * repeats;
	double across = fmin(ceil(shades * run_x / length), tile.width);
	double down = fmin(ceil(shades * run_y / length), tile.height);
	across = run_x / length < 0.001 ? 1.0 : across;
	down = run_y / length < 0.001 ? 1.0 : down;
	if (across * down > MAX_GRADIENT_CELLS)
	{
		const double less = sqrt(MAX_GRADIENT_CELLS / (across * down));
		across = fmax(1.0, floor(across * less));
		down = fmax(1.0, floor(down * less));
	}
	area = common(in_view(r, area), tile);
	const double cx = tile.width / 2.0;
	const double cy = tile.height / 2.0;
	for (int row = 0; row < (int)down; row++)
	{
		const int top = (int)(tile.height * (double)row / down);
		const int bottom = (int)(tile.height * (row + 1.0) / down);
		if (tile.y + bottom <= area.y || tile.y + top >= area.y + area.height)
		{
			continue;
		}
		for (int column = 0; column < (int)across; column++)
		{
			const int left = (int)(tile.width * (double)column / across);
			const int right = (int)(tile.width * (column + 1.0) / across);
			const double t = (((left + right) / 2.0 - cx) * g.dx + ((top + bottom) / 2.0 - cy) * g.dy) / length + 0.5;
			const wv_pos cell = {tile.x + left, tile.y + top, right - left, bottom - top};
			fill_shape(r, s, NULL, common(cell, area), gradient_color(&g, t));
		}
	}
}
/* ---- The renderer -------------------------------------------------------------------------------------------- */

wv_size wv_image_size(const wv_image* img)
{
	const wv_host* h = wv_current_host();
	if (img && h && h->image_size)
	{
		return h->image_size(h->ctx, img);
	}
	wv_size none = {0, 0};
	return none;
}

static wv_pos pos_of(int x, int y, int width, int height)
{
	wv_pos p = {x, y, width, height};
	return p;
}

static void apply_clip(wv_renderer* r)
{
	if (r->clips.len && WV_BACK(&r->clips).width >= 0)
	{
		r->dc->push_clip(r->dc->ctx, WV_BACK(&r->clips));
		++r->clip_depth;
	}
}

static void release_clip(wv_renderer* r)
{
	if (r->clip_depth > 0)
	{
		r->dc->pop_clip(r->dc->ctx);
		--r->clip_depth;
	}
}

static void fill_rect(wv_renderer* r, wv_pos pos, wv_color color)
{
	r->dc->fill_rect(r->dc->ctx, pos, color);
}

void wv_renderer_fill_rect(wv_renderer* r, wv_pos pos, wv_color color)
{
	apply_clip(r);
	fill_rect(r, pos, color);
	release_clip(r);
}

void wv_renderer_draw_image(wv_renderer* r, const wv_image* img, wv_pos pos)
{
	if (img && pos.width > 0 && pos.height > 0)
	{
		r->dc->draw_image(r->dc->ctx, img, pos);
	}
}

void wv_renderer_draw_text(wv_renderer* r, const char* text, size_t len, wv_font font, wv_color color, wv_pos pos)
{
	apply_clip(r);
	r->dc->draw_text(r->dc->ctx, wv_pos_left(pos), wv_pos_top(pos), dd_string_make((const uint8_t*)text, len), font,
	                 color);
	release_clip(r);
}

void wv_renderer_draw_marker(wv_renderer* r, const wv_list_marker* marker)
{
	apply_clip(r);
	/* The element already sized the marker box to the bullet. */
	const wv_pos p = marker->pos;
	switch (marker->marker_type)
	{
	case WV_LIST_STYLE_TYPE_CIRCLE: r->dc->draw_ellipse(r->dc->ctx, p, marker->color, 1); break;
	case WV_LIST_STYLE_TYPE_DISC: r->dc->fill_ellipse(r->dc->ctx, p, marker->color); break;
	case WV_LIST_STYLE_TYPE_SQUARE: fill_rect(r, p, marker->color); break;
	case WV_LIST_STYLE_TYPE_DISCLOSURE_CLOSED:
		for (int row = 0; row < p.height; row++)
		{
			const int reach = 2 * wv_min(row, p.height - 1 - row) + 1;
			fill_rect(r, (wv_pos){p.x, p.y + row, wv_min(reach, p.width), 1}, marker->color);
		}
		break;
	case WV_LIST_STYLE_TYPE_DISCLOSURE_OPEN:
		for (int row = 0; 2 * row < p.width; row++)
		{
			fill_rect(r, (wv_pos){p.x + row, p.y + row, p.width - 2 * row, 1}, marker->color);
		}
		break;
	case WV_LIST_STYLE_TYPE_NONE:
	case WV_LIST_STYLE_TYPE_ARMENIAN:
	case WV_LIST_STYLE_TYPE_CJK_IDEOGRAPHIC:
	case WV_LIST_STYLE_TYPE_DECIMAL:
	case WV_LIST_STYLE_TYPE_DECIMAL_LEADING_ZERO:
	case WV_LIST_STYLE_TYPE_GEORGIAN:
	case WV_LIST_STYLE_TYPE_HEBREW:
	case WV_LIST_STYLE_TYPE_HIRAGANA:
	case WV_LIST_STYLE_TYPE_HIRAGANA_IROHA:
	case WV_LIST_STYLE_TYPE_KATAKANA:
	case WV_LIST_STYLE_TYPE_KATAKANA_IROHA:
	case WV_LIST_STYLE_TYPE_LOWER_ALPHA:
	case WV_LIST_STYLE_TYPE_LOWER_GREEK:
	case WV_LIST_STYLE_TYPE_LOWER_LATIN:
	case WV_LIST_STYLE_TYPE_LOWER_ROMAN:
	case WV_LIST_STYLE_TYPE_UPPER_ALPHA:
	case WV_LIST_STYLE_TYPE_UPPER_LATIN:
	case WV_LIST_STYLE_TYPE_UPPER_ROMAN:
		if (marker->text && marker->text[0])
		{
			r->dc->draw_text(r->dc->ctx, p.x, p.y, wv_s(marker->text), marker->font, marker->color);
		}
		break;
	}
	release_clip(r);
}

/* Tiles drawn for one background at most: a tiny image repeated over a huge box would otherwise make millions of
   draws. */
enum
{
	WV_MAX_BACKGROUND_TILES = 1 << 16,
	WV_MAX_GRADIENT_TILES = 1 << 10
};

/* The first tile edge at or before lo, on the grid of tiles of size step through origin. */
static int64_t tile_start(int64_t origin, int64_t step, int64_t lo)
{
	int64_t k = (lo - origin) / step;
	if (origin + k * step > lo)
	{
		--k;
	}
	return origin + k * step;
}

/* A picture inside a rounded box, a row of pixels at a time beside its corners. */
static void draw_rounded_image(const wv_renderer* r, const shape* s, const wv_image* image, wv_pos tile, wv_pos area)
{
	const wv_device* dc = r->dc;
	const corner* c = s->corners;
	const int top = s->box.y + (int)ceil(fmax(c[TOP_LEFT].y, c[TOP_RIGHT].y));
	const int bottom = s->box.y + s->box.height - (int)ceil(fmax(c[BOTTOM_LEFT].y, c[BOTTOM_RIGHT].y));
	area = common(area, tile);
	const int end = area.y + area.height;
	for (int y = area.y; y < end;)
	{
		const bool straight = y >= top && y < bottom;
		const int rows = straight ? wv_min(bottom, end) - y : 1;
		const span at = span_at(s, straight ? top + 0.5 : y + 0.5);
		const int from = (int)floor(at.from + 0.5);
		const wv_pos row = common(pos_of(from, y, (int)floor(at.to + 0.5) - from, rows), area);
		if (row.width > 0)
		{
			dc->push_clip(dc->ctx, row);
			dc->draw_image(dc->ctx, image, tile);
			dc->pop_clip(dc->ctx);
		}
		y += rows;
	}
}

/* The image or the gradient at its painted size, at (bg->position_x, bg->position_y) and repeated as bg->repeat asks, across area
   and no further: area is already clipped to. */
static void draw_img_bg(wv_renderer* r, const wv_background_paint* bg, const shape* s, wv_pos area, bool gradient)
{
	const int w = gradient ? bg->gradient_box.width : bg->image_size.width;
	const int h = gradient ? bg->gradient_box.height : bg->image_size.height;
	const int at_x = gradient ? bg->gradient_box.x : bg->position_x;
	const int at_y = gradient ? bg->gradient_box.y : bg->position_y;
	if (w <= 0 || h <= 0 || area.width <= 0 || area.height <= 0)
	{
		return;
	}
	const bool repeat_x = bg->repeat == WV_BACKGROUND_REPEAT_REPEAT_X || bg->repeat == WV_BACKGROUND_REPEAT_REPEAT;
	const bool repeat_y = bg->repeat == WV_BACKGROUND_REPEAT_REPEAT_Y || bg->repeat == WV_BACKGROUND_REPEAT_REPEAT;
	const int64_t left = repeat_x ? tile_start(at_x, w, area.x) : at_x;
	const int64_t top = repeat_y ? tile_start(at_y, h, area.y) : at_y;
	const int64_t right = repeat_x ? (int64_t)area.x + area.width : left + 1;
	const int64_t bottom = repeat_y ? (int64_t)area.y + area.height : top + 1;
	const wv_device* dc = r->dc;
	const int32_t most = gradient ? WV_MAX_GRADIENT_TILES : WV_MAX_BACKGROUND_TILES;
	int32_t drawn = 0;
	for (int64_t y = top; y < bottom; y += h)
	{
		for (int64_t x = left; x < right; x += w)
		{
			if (drawn++ == most)
			{
				return;
			}
			const wv_pos tile = pos_of((int)x, (int)y, w, h);
			if (gradient)
			{
				draw_gradient(r, bg->gradient, s, tile, area);
			}
			else if (!bg->masked && s->round)
			{
				draw_rounded_image(r, s, bg->image, tile, area);
			}
			else if (!bg->masked)
			{
				dc->draw_image(dc->ctx, bg->image, tile);
			}
			else if (dc->draw_tinted_image && bg->color.alpha > 0)
			{
				dc->draw_tinted_image(dc->ctx, bg->image, tile, bg->color);
			}
		}
	}
}

static void draw_layer(wv_renderer* r, const wv_background_paint* bg, const shape* s, bool gradient)
{
	const wv_device* dc = r->dc;
	/* Tiles are needed only where they can be seen. */
	dc->push_clip(dc->ctx, s->box);
	draw_img_bg(r, bg, s, in_view(r, s->box), gradient);
	dc->pop_clip(dc->ctx);
}

void wv_renderer_draw_background(wv_renderer* r, const wv_background_paint* bg)
{
	apply_clip(r);
	/* The root's background is the canvas's, unclipped; any other is clipped to its background-clip box. */
	const wv_pos paint_box = bg->is_root ? bg->border_box : bg->clip_box;
	shape s = {paint_box, {{0.0, 0.0}}, false};
	if (!bg->is_root)
	{
		s = shape_of(bg->border_box, &bg->border_radius);
		s = inset(s, paint_box.x - bg->border_box.x, paint_box.y - bg->border_box.y,
		          wv_pos_right(bg->border_box) - wv_pos_right(paint_box),
		          wv_pos_bottom(bg->border_box) - wv_pos_bottom(paint_box));
		s.box = paint_box;
	}
	if (bg->color.alpha > 0 && !bg->masked)
	{
		if (s.round)
		{
			fill_shape(r, &s, NULL, s.box, bg->color);
		}
		else
		{
			fill_rect(r, paint_box, bg->color);
		}
	}
	const bool gradient = bg->gradient && !bg->masked;
	if (gradient && (bg->gradient->below_picture || !bg->image))
	{
		draw_layer(r, bg, &s, true);
	}
	if (bg->image)
	{
		draw_layer(r, bg, &s, false);
	}
	if (gradient && bg->image && !bg->gradient->below_picture)
	{
		draw_layer(r, bg, &s, true);
	}
	release_clip(r);
}

void wv_renderer_set_clip(wv_renderer* r, wv_pos pos, bool valid_x, bool valid_y)
{
	wv_pos clip = pos;
	if (!valid_x)
	{
		clip.x = r->client_pos.x;
		clip.width = r->client_pos.width;
	}
	if (!valid_y)
	{
		clip.y = r->client_pos.y;
		clip.height = r->client_pos.height;
	}
	clip.width = wv_max(clip.width, 0);
	clip.height = wv_max(clip.height, 0);
	if (r->clips.len && WV_BACK(&r->clips).width >= 0)
	{
		clip = common(clip, WV_BACK(&r->clips));
	}
	WV_PUSH(r->arena, &r->clips, clip);
}

void wv_renderer_set_clip_base(wv_renderer* r, uint32_t depth)
{
	const wv_pos none = {0, 0, -1, -1};
	const wv_pos clip = depth > 0 && depth <= r->clips.len ? r->clips.p[depth - 1] : none;
	WV_PUSH(r->arena, &r->clips, clip);
}

void wv_renderer_del_clip(wv_renderer* r)
{
	if (r->clips.len)
	{
		r->clips.len--;
	}
}

static int painted_width(const wv_border* side)
{
	return side->style > WV_BORDER_STYLE_HIDDEN ? wv_round_f(wv_length_val(&side->width)) : 0;
}

static bool same_color(wv_color a, wv_color b)
{
	return a.red == b.red && a.green == b.green && a.blue == b.blue && a.alpha == b.alpha;
}

void wv_renderer_draw_borders(wv_renderer* r, const wv_borders* borders, wv_pos pos, bool root)
{
	(void)root;
	apply_clip(r);
	const wv_border* sides[4] = {&borders->left, &borders->top, &borders->right, &borders->bottom};
	int widths[4];
	const wv_color* color = NULL;
	bool alike = true;
	for (int i = 0; i < 4; i++)
	{
		widths[i] = painted_width(sides[i]);
		if (widths[i] > 0)
		{
			alike = alike && (!color || same_color(*color, sides[i]->color));
			color = color ? color : &sides[i]->color;
		}
	}
	const shape s = shape_of(pos, &borders->radius);
	if (s.round && alike && color)
	{
		const shape hole = inset(s, widths[0], widths[1], widths[2], widths[3]);
		fill_shape(r, &s, &hole, pos, *color);
		release_clip(r);
		return;
	}
	/* Square corners where the sides differ. */
	if (widths[0] > 0)
	{
		fill_rect(r, pos_of(pos.x, pos.y, widths[0], pos.height), borders->left.color);
	}
	if (widths[2] > 0)
	{
		fill_rect(r, pos_of(wv_pos_right(pos) - widths[2], pos.y, widths[2], pos.height), borders->right.color);
	}
	if (widths[1] > 0)
	{
		fill_rect(r, pos_of(pos.x, pos.y, pos.width, widths[1]), borders->top.color);
	}
	if (widths[3] > 0)
	{
		fill_rect(r, pos_of(pos.x, wv_pos_bottom(pos) - widths[3], pos.width, widths[3]), borders->bottom.color);
	}
	release_clip(r);
}
