/* pt_svg.c - The shapes of an SVG drawing into pixels.

   Enough of SVG for the logos and icons pages are made of: paths, the basic shapes, groups, transforms, <use>, flat
   fills and strokes, and simple class rules. A gradient is painted in the mean of its stops. Text, filters, clips,
   masks and patterns are not drawn. The text is untrusted: everything it can multiply is charged to one budget, and a
   drawing that spends it stops where it is. */
#include "pt.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum
{
	SVG_MAX_DEPTH = 48,
	SVG_MAX_USE_DEPTH = 4,
	SVG_MAX_RULES = 128,
	SVG_MAX_POINTS = 1 << 19,
	SVG_MAX_EDGES = 1 << 20,
	/* Sample rows in a pixel row. */
	SVG_SAMPLES = 5
};

/* Bytes scanned, points made and edges crossed, all together. */
#define SVG_BUDGET ((int64_t)60000000)
#define SVG_LIMIT 1.0e7
#define SVG_PI 3.14159265358979323846

typedef struct svg_matrix
{
	double a, b, c, d, e, f;
} svg_matrix;

typedef struct svg_paint
{
	uint8_t r, g, b;
	double alpha;
	bool none;
} svg_paint;

typedef enum svg_end
{
	SVG_END_PLAIN, /* A butt cap, or a mitred join. */
	SVG_END_ROUND,
	SVG_END_SQUARE, /* A square cap, or a bevelled join. */
} svg_end;

typedef struct svg_state
{
	svg_matrix m;
	svg_paint color;
	svg_paint fill;
	svg_paint stroke;
	double opacity;
	double fill_opacity;
	double stroke_opacity;
	double stroke_width;
	double miter;
	double view_w;
	double view_h;
	svg_end cap;
	svg_end join;
	bool evenodd;
	bool hidden;
} svg_state;

typedef struct svg_point
{
	double x, y;
} svg_point;

typedef struct svg_edge
{
	double x0, y0, x1, y1;
	int32_t dir;
} svg_edge;

typedef struct svg_crossing
{
	double x;
	int32_t dir;
} svg_crossing;

typedef struct svg_rule
{
	dd_string selector;
	dd_string body;
} svg_rule;

typedef struct svg_canvas
{
	const dd_allocator* alloc;
	dd_string text;
	uint8_t* pixels; /* Premultiplied until the end. */
	size_t stride;
	int32_t width;
	int32_t height;
	int64_t budget;
	bool drew;

	/* The path being made, in its own units: a contour runs from one start to the next. */
	svg_point* points;
	size_t point_count;
	size_t point_cap;
	uint8_t* starts; /* Per point: 1 begins a contour, 2 ends a closed one, 3 both. */
	size_t starts_cap;

	svg_edge* edges;
	size_t edge_count;
	size_t edge_cap;
	uint32_t* active;
	size_t active_cap;
	svg_crossing* crossings;
	size_t crossing_cap;
	float* coverage;

	svg_rule rules[SVG_MAX_RULES];
	uint32_t rule_count;
} svg_canvas;

typedef struct svg_tag
{
	dd_string name;
	dd_string attributes;
	size_t end; /* Just past its '>'. */
	bool closing;
	bool empty;
} svg_tag;

/* ---- Scanning ------------------------------------------------------------------------------------------------ */

static bool is_blank(uint8_t c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static uint8_t lower_of(uint8_t c)
{
	return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c;
}

static dd_string slice_of(dd_string s, size_t from, size_t to)
{
	return dd_string_make(s.p + from, to - from);
}

static bool same(dd_string s, const char* word)
{
	const size_t n = strlen(word);
	if (s.len != n)
	{
		return false;
	}
	for (size_t i = 0; i < n; ++i)
	{
		if (lower_of(s.p[i]) != lower_of((uint8_t)word[i]))
		{
			return false;
		}
	}
	return true;
}

static bool begins(dd_string s, const char* word)
{
	const size_t n = strlen(word);
	return s.len >= n && same(dd_string_make(s.p, n), word);
}

static dd_string trimmed(dd_string s)
{
	size_t from = 0;
	size_t to = s.len;
	while (from < to && is_blank(s.p[from]))
	{
		++from;
	}
	while (to > from && is_blank(s.p[to - 1]))
	{
		--to;
	}
	return to > from ? slice_of(s, from, to) : dd_string_make(NULL, 0);
}

/* The first `word` at or after `from`; s.len when there is none. */
static size_t find_from(dd_string s, size_t from, const char* word)
{
	const size_t n = strlen(word);
	for (size_t i = from; i + n <= s.len; ++i)
	{
		if (memcmp(s.p + i, word, n) == 0)
		{
			return i;
		}
	}
	return s.len;
}

/* The next number of a list, past blanks and commas. SVG runs them together: "1.5.5-2" is three. */
static bool next_number(dd_string s, size_t* at, double* out)
{
	size_t i = *at;
	while (i < s.len && (is_blank(s.p[i]) || s.p[i] == ','))
	{
		++i;
	}
	bool negative = false;
	if (i < s.len && (s.p[i] == '-' || s.p[i] == '+'))
	{
		negative = s.p[i] == '-';
		++i;
	}
	double value = 0.0;
	double scale = 1.0;
	bool digits = false;
	for (; i < s.len && s.p[i] >= '0' && s.p[i] <= '9'; ++i)
	{
		value = value * 10.0 + (s.p[i] - '0');
		digits = true;
	}
	if (i < s.len && s.p[i] == '.')
	{
		for (++i; i < s.len && s.p[i] >= '0' && s.p[i] <= '9'; ++i)
		{
			scale *= 0.1;
			value += scale * (s.p[i] - '0');
			digits = true;
		}
	}
	if (!digits)
	{
		return false;
	}
	/* An exponent, but not the "em" of a unit. */
	if (i + 1 < s.len && (s.p[i] == 'e' || s.p[i] == 'E'))
	{
		size_t j = i + 1;
		bool down = false;
		if (s.p[j] == '-' || s.p[j] == '+')
		{
			down = s.p[j] == '-';
			++j;
		}
		if (j < s.len && s.p[j] >= '0' && s.p[j] <= '9')
		{
			int32_t power = 0;
			for (; j < s.len && s.p[j] >= '0' && s.p[j] <= '9'; ++j)
			{
				power = power < 400 ? power * 10 + (s.p[j] - '0') : power;
			}
			value *= pow(10.0, down ? -power : power);
			i = j;
		}
	}
	*at = i;
	*out = isfinite(value) ? (negative ? -value : value) : 0.0;
	return true;
}

/* A length in the drawing's units, a percentage being of `base`. */
static double length_of(dd_string s, double base, double otherwise)
{
	size_t at = 0;
	double value = 0.0;
	if (!next_number(s, &at, &value))
	{
		return otherwise;
	}
	const dd_string unit = trimmed(slice_of(s, at, s.len));
	return same(unit, "%") ? value * base / 100.0 : same(unit, "em") || same(unit, "rem") ? value * 16.0 : value;
}

static bool next_attribute(dd_string s, size_t* at, dd_string* name, dd_string* value)
{
	size_t i = *at;
	while (i < s.len && (is_blank(s.p[i]) || s.p[i] == '/'))
	{
		++i;
	}
	const size_t from = i;
	while (i < s.len && !is_blank(s.p[i]) && s.p[i] != '=')
	{
		++i;
	}
	if (i == from && i >= s.len)
	{
		return false;
	}
	*name = slice_of(s, from, i);
	*value = dd_string_make(NULL, 0);
	while (i < s.len && is_blank(s.p[i]))
	{
		++i;
	}
	if (i < s.len && s.p[i] == '=')
	{
		++i;
		while (i < s.len && is_blank(s.p[i]))
		{
			++i;
		}
		if (i < s.len && (s.p[i] == '"' || s.p[i] == '\''))
		{
			const uint8_t quote = s.p[i++];
			const size_t start = i;
			while (i < s.len && s.p[i] != quote)
			{
				++i;
			}
			*value = slice_of(s, start, i);
			i += i < s.len ? 1 : 0;
		}
		else
		{
			const size_t start = i;
			while (i < s.len && !is_blank(s.p[i]))
			{
				++i;
			}
			*value = slice_of(s, start, i);
		}
	}
	*at = i;
	return true;
}

static dd_string attribute(dd_string attributes, const char* wanted)
{
	size_t at = 0;
	dd_string name;
	dd_string value;
	dd_string found = dd_string_make(NULL, 0);
	while (next_attribute(attributes, &at, &name, &value))
	{
		if (same(name, wanted))
		{
			found = value;
		}
	}
	return found;
}

/* The next tag at or after `from`, comments and declarations stepped over. */
static bool next_tag(dd_string s, size_t from, svg_tag* tag)
{
	for (size_t i = from; i < s.len; ++i)
	{
		if (s.p[i] != '<')
		{
			continue;
		}
		const dd_string rest = slice_of(s, i, s.len);
		if (begins(rest, "<!--"))
		{
			i = find_from(s, i + 4, "-->") + 2;
			continue;
		}
		if (begins(rest, "<![CDATA["))
		{
			i = find_from(s, i + 9, "]]>") + 2;
			continue;
		}
		if (i + 1 < s.len && (s.p[i + 1] == '!' || s.p[i + 1] == '?'))
		{
			while (i < s.len && s.p[i] != '>')
			{
				++i;
			}
			continue;
		}
		memset(tag, 0, sizeof *tag);
		size_t j = i + 1;
		if (j < s.len && s.p[j] == '/')
		{
			tag->closing = true;
			++j;
		}
		const size_t name = j;
		while (j < s.len && !is_blank(s.p[j]) && s.p[j] != '>' && s.p[j] != '/')
		{
			++j;
		}
		tag->name = slice_of(s, name, j);
		/* A prefix is dropped: svg:path is path. */
		for (size_t k = 0; k < tag->name.len; ++k)
		{
			if (tag->name.p[k] == ':')
			{
				tag->name = slice_of(tag->name, k + 1, tag->name.len);
				break;
			}
		}
		const size_t first = j;
		uint8_t quote = 0;
		while (j < s.len && (quote != 0 || s.p[j] != '>'))
		{
			quote = quote != 0 ? (s.p[j] == quote ? 0 : quote) : (s.p[j] == '"' || s.p[j] == '\'') ? s.p[j] : 0;
			++j;
		}
		tag->attributes = slice_of(s, first, j);
		tag->empty = j > first && s.p[j - 1] == '/';
		tag->end = j < s.len ? j + 1 : j;
		return true;
	}
	return false;
}

/* ---- Matrices ------------------------------------------------------------------------------------------------ */

static svg_matrix product(svg_matrix m, svg_matrix n)
{
	const svg_matrix r = {m.a * n.a + m.c * n.b, m.b * n.a + m.d * n.b,       m.a * n.c + m.c * n.d,
	                      m.b * n.c + m.d * n.d, m.a * n.e + m.c * n.f + m.e, m.b * n.e + m.d * n.f + m.f};
	return r;
}

static svg_matrix moved(double x, double y)
{
	return (svg_matrix){1.0, 0.0, 0.0, 1.0, x, y};
}

static double within(double v)
{
	return isfinite(v) ? (v > SVG_LIMIT ? SVG_LIMIT : v < -SVG_LIMIT ? -SVG_LIMIT : v) : 0.0;
}

static svg_point apply(svg_matrix m, svg_point p)
{
	return (svg_point){within(m.a * p.x + m.c * p.y + m.e), within(m.b * p.x + m.d * p.y + m.f)};
}

/* Roughly how many pixels a unit is. */
static double scale_of(svg_matrix m)
{
	const double s = sqrt(fabs(m.a * m.d - m.b * m.c));
	return isfinite(s) ? s : 0.0;
}

static svg_matrix transform_of(dd_string s)
{
	svg_matrix m = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
	size_t at = 0;
	while (at < s.len)
	{
		while (at < s.len && (is_blank(s.p[at]) || s.p[at] == ','))
		{
			++at;
		}
		const size_t from = at;
		while (at < s.len && s.p[at] != '(')
		{
			++at;
		}
		if (at >= s.len)
		{
			break;
		}
		const dd_string name = trimmed(slice_of(s, from, at));
		++at;
		double v[6] = {0};
		int32_t n = 0;
		while (n < 6 && next_number(s, &at, &v[n]))
		{
			++n;
		}
		while (at < s.len && s.p[at] != ')')
		{
			++at;
		}
		++at;
		if (same(name, "translate"))
		{
			m = product(m, moved(v[0], v[1]));
		}
		else if (same(name, "scale"))
		{
			m = product(m, (svg_matrix){v[0], 0.0, 0.0, n > 1 ? v[1] : v[0], 0.0, 0.0});
		}
		else if (same(name, "rotate"))
		{
			const double r = v[0] * SVG_PI / 180.0;
			m = product(m, moved(v[1], v[2]));
			m = product(m, (svg_matrix){cos(r), sin(r), -sin(r), cos(r), 0.0, 0.0});
			m = product(m, moved(-v[1], -v[2]));
		}
		else if (same(name, "skewx"))
		{
			m = product(m, (svg_matrix){1.0, 0.0, tan(v[0] * SVG_PI / 180.0), 1.0, 0.0, 0.0});
		}
		else if (same(name, "skewy"))
		{
			m = product(m, (svg_matrix){1.0, tan(v[0] * SVG_PI / 180.0), 0.0, 1.0, 0.0, 0.0});
		}
		else if (same(name, "matrix") && n == 6)
		{
			m = product(m, (svg_matrix){v[0], v[1], v[2], v[3], v[4], v[5]});
		}
	}
	return m;
}

/* The matrix that shows a viewBox in a width x height viewport. */
static svg_matrix view_matrix(dd_string attributes, double width, double height, double* view_w, double* view_h)
{
	double v[4] = {0};
	size_t at = 0;
	const dd_string box = attribute(attributes, "viewBox");
	for (int32_t i = 0; i < 4; ++i)
	{
		if (!next_number(box, &at, &v[i]))
		{
			v[2] = 0.0;
			break;
		}
	}
	if (!(v[2] > 0.0) || !(v[3] > 0.0))
	{
		*view_w = width;
		*view_h = height;
		return moved(0.0, 0.0);
	}
	*view_w = v[2];
	*view_h = v[3];
	double sx = width / v[2];
	double sy = height / v[3];
	double dx = 0.0;
	double dy = 0.0;
	const dd_string aspect = trimmed(attribute(attributes, "preserveAspectRatio"));
	if (!begins(aspect, "none"))
	{
		const bool slice = find_from(aspect, 0, "slice") < aspect.len;
		const double s = (sx < sy) != slice ? sx : sy;
		dx = (width - s * v[2]) * (begins(aspect, "xMin") ? 0.0 : begins(aspect, "xMax") ? 1.0 : 0.5);
		dy = (height - s * v[3]) * (find_from(aspect, 0, "YMin") < aspect.len   ? 0.0
		                            : find_from(aspect, 0, "YMax") < aspect.len ? 1.0
		                                                                        : 0.5);
		sx = s;
		sy = s;
	}
	return (svg_matrix){sx, 0.0, 0.0, sy, dx - v[0] * sx, dy - v[1] * sy};
}

/* ---- Paint --------------------------------------------------------------------------------------------------- */

static int32_t hex_of(uint8_t c)
{
	return c >= '0' && c <= '9' ? c - '0' : lower_of(c) >= 'a' && lower_of(c) <= 'f' ? lower_of(c) - 'a' + 10 : -1;
}

static bool color_of(dd_string s, svg_paint* out)
{
	static const struct
	{
		const char* name;
		uint8_t r, g, b;
	} names[] = {{"black", 0, 0, 0},      {"white", 255, 255, 255}, {"red", 255, 0, 0},      {"green", 0, 128, 0},
	             {"blue", 0, 0, 255},     {"gray", 128, 128, 128},  {"grey", 128, 128, 128}, {"silver", 192, 192, 192},
	             {"yellow", 255, 255, 0}, {"orange", 255, 165, 0},  {"purple", 128, 0, 128}, {"navy", 0, 0, 128},
	             {"maroon", 128, 0, 0},   {"teal", 0, 128, 128},    {"lime", 0, 255, 0},     {"aqua", 0, 255, 255},
	             {"cyan", 0, 255, 255},   {"magenta", 255, 0, 255}, {"olive", 128, 128, 0},  {"gold", 255, 215, 0}};
	s = trimmed(s);
	svg_paint p = {0, 0, 0, 1.0, false};
	if (s.len == 0)
	{
		return false;
	}
	if (s.p[0] == '#')
	{
		int32_t h[8];
		const size_t n = s.len - 1;
		if (n != 3 && n != 4 && n != 6 && n != 8)
		{
			return false;
		}
		for (size_t i = 0; i < n; ++i)
		{
			h[i] = hex_of(s.p[i + 1]);
			if (h[i] < 0)
			{
				return false;
			}
		}
		const bool brief = n < 6;
		p.r = (uint8_t)(brief ? h[0] * 17 : h[0] * 16 + h[1]);
		p.g = (uint8_t)(brief ? h[1] * 17 : h[2] * 16 + h[3]);
		p.b = (uint8_t)(brief ? h[2] * 17 : h[4] * 16 + h[5]);
		p.alpha = n == 4 ? h[3] / 15.0 : n == 8 ? (h[6] * 16 + h[7]) / 255.0 : 1.0;
		*out = p;
		return true;
	}
	if (begins(s, "rgb"))
	{
		size_t at = 0;
		while (at < s.len && s.p[at] != '(')
		{
			++at;
		}
		++at;
		double v[4] = {0.0, 0.0, 0.0, 1.0};
		for (int32_t i = 0; i < 4; ++i)
		{
			while (at < s.len && s.p[at] == '/')
			{
				++at;
			}
			if (at >= s.len || !next_number(s, &at, &v[i]))
			{
				if (i < 3)
				{
					return false;
				}
				break;
			}
			if (at < s.len && s.p[at] == '%')
			{
				v[i] *= i < 3 ? 2.55 : 0.01;
				++at;
			}
			while (at < s.len && (is_blank(s.p[at]) || s.p[at] == ','))
			{
				++at;
			}
			v[i] = v[i]<0.0 ? 0.0 : v[i]>(i < 3 ? 255.0 : 1.0) ? (i < 3 ? 255.0 : 1.0) : v[i];
		}
		p.r = (uint8_t)(v[0] + 0.5);
		p.g = (uint8_t)(v[1] + 0.5);
		p.b = (uint8_t)(v[2] + 0.5);
		p.alpha = v[3];
		*out = p;
		return true;
	}
	if (same(s, "transparent"))
	{
		p.none = true;
		*out = p;
		return true;
	}
	for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i)
	{
		if (same(s, names[i].name))
		{
			p.r = names[i].r;
			p.g = names[i].g;
			p.b = names[i].b;
			*out = p;
			return true;
		}
	}
	return false;
}

/* The element with this id: where its tag starts. */
static bool find_id(svg_canvas* c, dd_string id, size_t* at, svg_tag* tag)
{
	size_t from = 0;
	while (id.len != 0 && c->budget > 0 && next_tag(c->text, from, tag))
	{
		c->budget -= (int64_t)(tag->end - from);
		if (!tag->closing && dd_string_eq(attribute(tag->attributes, "id"), id))
		{
			*at = tag->end - 1;
			while (*at > from && c->text.p[*at] != '<')
			{
				--*at;
			}
			return true;
		}
		from = tag->end;
	}
	return false;
}

static dd_string style_value(dd_string style, const char* wanted)
{
	size_t at = 0;
	dd_string found = dd_string_make(NULL, 0);
	while (at < style.len)
	{
		const size_t from = at;
		while (at < style.len && style.p[at] != ';')
		{
			++at;
		}
		const dd_string one = slice_of(style, from, at);
		++at;
		for (size_t i = 0; i < one.len; ++i)
		{
			if (one.p[i] == ':')
			{
				if (same(trimmed(slice_of(one, 0, i)), wanted))
				{
					found = trimmed(slice_of(one, i + 1, one.len));
				}
				break;
			}
		}
	}
	return found;
}

/* The mean colour of a gradient's stops, those of the gradient it refers to when it has none. */
static bool gradient_of(svg_canvas* c, dd_string id, svg_paint* out)
{
	for (int32_t hop = 0; hop < 4; ++hop)
	{
		size_t at = 0;
		svg_tag tag;
		if (!find_id(c, id, &at, &tag))
		{
			return false;
		}
		const dd_string kind = tag.name;
		const dd_string attributes = tag.attributes;
		double sum[4] = {0};
		int32_t stops = 0;
		size_t from = tag.end;
		while (!tag.empty && c->budget > 0 && next_tag(c->text, from, &tag))
		{
			c->budget -= (int64_t)(tag.end - from);
			from = tag.end;
			if (tag.closing && dd_string_eq(tag.name, kind))
			{
				break;
			}
			if (tag.closing || !same(tag.name, "stop"))
			{
				tag.empty = false;
				continue;
			}
			const dd_string style = attribute(tag.attributes, "style");
			dd_string color = style_value(style, "stop-color");
			dd_string opacity = style_value(style, "stop-opacity");
			color = color.len ? color : attribute(tag.attributes, "stop-color");
			opacity = opacity.len ? opacity : attribute(tag.attributes, "stop-opacity");
			svg_paint p = {0, 0, 0, 1.0, false};
			(void)color_of(color, &p);
			const double alpha = p.none ? 0.0 : p.alpha * length_of(opacity, 1.0, 1.0);
			sum[0] += p.r * alpha;
			sum[1] += p.g * alpha;
			sum[2] += p.b * alpha;
			sum[3] += alpha;
			++stops;
			tag.empty = false;
		}
		if (stops > 0)
		{
			const double total = sum[3] > 0.0 ? sum[3] : 1.0;
			const double alpha = sum[3] / stops;
			out->r = (uint8_t)fmin(255.0, fmax(0.0, sum[0] / total + 0.5));
			out->g = (uint8_t)fmin(255.0, fmax(0.0, sum[1] / total + 0.5));
			out->b = (uint8_t)fmin(255.0, fmax(0.0, sum[2] / total + 0.5));
			out->alpha = fmin(1.0, fmax(0.0, alpha));
			out->none = false;
			return true;
		}
		dd_string href = attribute(attributes, "href");
		href = href.len ? href : attribute(attributes, "xlink:href");
		if (href.len < 2 || href.p[0] != '#')
		{
			return false;
		}
		id = slice_of(href, 1, href.len);
	}
	return false;
}

static void set_paint(svg_canvas* c, const svg_state* st, dd_string value, svg_paint* paint)
{
	value = trimmed(value);
	if (same(value, "none"))
	{
		paint->none = true;
	}
	else if (same(value, "currentColor"))
	{
		*paint = st->color;
	}
	else if (begins(value, "url("))
	{
		size_t from = 4;
		while (from < value.len &&
		       (value.p[from] == '#' || value.p[from] == '"' || value.p[from] == '\'' || is_blank(value.p[from])))
		{
			++from;
		}
		size_t to = from;
		while (to < value.len && value.p[to] != ')' && value.p[to] != '"' && value.p[to] != '\'')
		{
			++to;
		}
		if (!gradient_of(c, slice_of(value, from, to), paint))
		{
			paint->none = true;
		}
	}
	else
	{
		(void)color_of(value, paint);
	}
}

static double unit_of(dd_string value)
{
	const double v = length_of(value, 1.0, 1.0);
	return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
}

static void set_property(svg_canvas* c, svg_state* st, dd_string name, dd_string value)
{
	value = trimmed(value);
	if (value.len == 0 || same(value, "inherit"))
	{
		return;
	}
	if (same(name, "color"))
	{
		set_paint(c, st, value, &st->color);
	}
	else if (same(name, "fill"))
	{
		set_paint(c, st, value, &st->fill);
	}
	else if (same(name, "stroke"))
	{
		set_paint(c, st, value, &st->stroke);
	}
	else if (same(name, "opacity"))
	{
		st->opacity *= unit_of(value);
	}
	else if (same(name, "fill-opacity"))
	{
		st->fill_opacity = unit_of(value);
	}
	else if (same(name, "stroke-opacity"))
	{
		st->stroke_opacity = unit_of(value);
	}
	else if (same(name, "stroke-width"))
	{
		st->stroke_width = within(fmax(0.0, length_of(value, st->view_w, st->stroke_width)));
	}
	else if (same(name, "stroke-miterlimit"))
	{
		st->miter = length_of(value, 1.0, 4.0);
	}
	else if (same(name, "stroke-linecap"))
	{
		st->cap = same(value, "round") ? SVG_END_ROUND : same(value, "square") ? SVG_END_SQUARE : SVG_END_PLAIN;
	}
	else if (same(name, "stroke-linejoin"))
	{
		st->join = same(value, "round") ? SVG_END_ROUND : same(value, "bevel") ? SVG_END_SQUARE : SVG_END_PLAIN;
	}
	else if (same(name, "fill-rule"))
	{
		st->evenodd = same(value, "evenodd");
	}
	else if (same(name, "display"))
	{
		st->hidden = st->hidden || same(value, "none");
	}
	else if (same(name, "visibility"))
	{
		st->hidden = st->hidden || same(value, "hidden");
	}
	else if (same(name, "transform"))
	{
		st->m = product(st->m, transform_of(value));
	}
}

static void set_declarations(svg_canvas* c, svg_state* st, dd_string body)
{
	size_t at = 0;
	while (at < body.len)
	{
		const size_t from = at;
		while (at < body.len && body.p[at] != ';')
		{
			++at;
		}
		const dd_string one = slice_of(body, from, at);
		++at;
		for (size_t i = 0; i < one.len; ++i)
		{
			if (one.p[i] == ':')
			{
				dd_string value = trimmed(slice_of(one, i + 1, one.len));
				for (size_t k = 0; k < value.len; ++k)
				{
					if (value.p[k] == '!')
					{
						value = slice_of(value, 0, k);
						break;
					}
				}
				set_property(c, st, trimmed(slice_of(one, 0, i)), value);
				break;
			}
		}
	}
}

/* The rules of the drawing's <style> elements: lists of a tag, a class or an id. */
static void read_rules(svg_canvas* c)
{
	size_t from = 0;
	svg_tag tag;
	while (c->rule_count < SVG_MAX_RULES && next_tag(c->text, from, &tag))
	{
		from = tag.end;
		if (tag.closing || tag.empty || !same(tag.name, "style"))
		{
			continue;
		}
		const size_t stop = find_from(c->text, from, "</");
		const dd_string sheet = slice_of(c->text, from, stop);
		from = stop;
		size_t at = 0;
		while (at < sheet.len && c->rule_count < SVG_MAX_RULES)
		{
			const size_t start = at;
			while (at < sheet.len && sheet.p[at] != '{')
			{
				++at;
			}
			const size_t open = at;
			while (at < sheet.len && sheet.p[at] != '}')
			{
				++at;
			}
			if (at >= sheet.len)
			{
				break;
			}
			dd_string selectors = trimmed(slice_of(sheet, start, open));
			if (begins(selectors, "<![CDATA["))
			{
				selectors = trimmed(slice_of(selectors, 9, selectors.len));
			}
			svg_rule* rule = &c->rules[c->rule_count++];
			rule->selector = selectors;
			rule->body = slice_of(sheet, open + 1, at);
			++at;
		}
	}
}

static bool has_class(dd_string classes, dd_string name)
{
	size_t at = 0;
	while (at < classes.len)
	{
		while (at < classes.len && is_blank(classes.p[at]))
		{
			++at;
		}
		const size_t from = at;
		while (at < classes.len && !is_blank(classes.p[at]))
		{
			++at;
		}
		if (at > from && dd_string_eq(slice_of(classes, from, at), name))
		{
			return true;
		}
	}
	return false;
}

static bool selects(svg_canvas* c, dd_string selectors, dd_string name, dd_string classes, dd_string id)
{
	c->budget -= (int64_t)(selectors.len / 4 + 1);
	size_t at = 0;
	while (at < selectors.len && c->budget > 0)
	{
		const size_t from = at;
		while (at < selectors.len && selectors.p[at] != ',')
		{
			++at;
		}
		const dd_string one = trimmed(slice_of(selectors, from, at));
		++at;
		if (one.len == 0)
		{
			continue;
		}
		const dd_string rest = slice_of(one, 1, one.len);
		const bool by_class = one.p[0] == '.';
		c->budget -= by_class ? (int64_t)(classes.len / 4) : 0;
		if (by_class          ? has_class(classes, rest)
		    : one.p[0] == '#' ? dd_string_eq(id, rest)
		                      : dd_string_eq(one, name) || same(one, "*"))
		{
			return true;
		}
	}
	return false;
}

static void set_style(svg_canvas* c, svg_state* st, const svg_tag* tag)
{
	dd_string name;
	dd_string value;
	/* The colour first: the paints may ask for it. */
	set_property(c, st, dd_string_cstr("color"), attribute(tag->attributes, "color"));
	size_t at = 0;
	while (next_attribute(tag->attributes, &at, &name, &value))
	{
		if (!same(name, "color"))
		{
			set_property(c, st, name, value);
		}
	}
	const dd_string classes = attribute(tag->attributes, "class");
	const dd_string id = attribute(tag->attributes, "id");
	for (uint32_t i = 0; i < c->rule_count && c->budget > 0; ++i)
	{
		if (selects(c, c->rules[i].selector, tag->name, classes, id))
		{
			c->budget -= (int64_t)c->rules[i].body.len;
			set_declarations(c, st, c->rules[i].body);
		}
	}
	set_declarations(c, st, attribute(tag->attributes, "style"));
	c->budget -= (int64_t)tag->attributes.len + c->rule_count;
}

/* ---- Paths --------------------------------------------------------------------------------------------------- */

static bool grow(const dd_allocator* alloc, void** p, size_t* cap, size_t need, size_t each, size_t most)
{
	if (need <= *cap)
	{
		return true;
	}
	if (need > most)
	{
		return false;
	}
	size_t next = *cap ? *cap * 2 : 256;
	while (next < need)
	{
		next *= 2;
	}
	void* made = dd_alloc(alloc, next * each);
	if (made == NULL)
	{
		return false;
	}
	if (*p != NULL)
	{
		memcpy(made, *p, *cap * each);
		dd_free(alloc, *p, *cap * each);
	}
	*p = made;
	*cap = next;
	return true;
}

static void add_point(svg_canvas* c, double x, double y, bool start)
{
	if (c->budget <= 0 ||
	    !grow(c->alloc, (void**)&c->points, &c->point_cap, c->point_count + 1, sizeof *c->points, SVG_MAX_POINTS) ||
	    !grow(c->alloc, (void**)&c->starts, &c->starts_cap, c->point_count + 1, 1, SVG_MAX_POINTS))
	{
		c->budget = 0;
		return;
	}
	c->budget -= 4;
	c->points[c->point_count] = (svg_point){within(x), within(y)};
	c->starts[c->point_count++] = start ? 1 : 0;
}

static void close_contour(svg_canvas* c)
{
	if (c->point_count > 0)
	{
		c->starts[c->point_count - 1] |= 2;
	}
}

static int32_t pieces(double length, double scale)
{
	const double n = sqrt(length * scale) * 1.2 + 2.0;
	return n > 64.0 ? 64 : n >= 2.0 ? (int32_t)n : 2;
}

static void add_cubic(svg_canvas* c, double scale, svg_point p0, svg_point p1, svg_point p2, svg_point p3)
{
	const int32_t n = pieces(hypot(p1.x - p0.x, p1.y - p0.y) + hypot(p2.x - p1.x, p2.y - p1.y) +
	                             hypot(p3.x - p2.x, p3.y - p2.y),
	                         scale);
	for (int32_t i = 1; i <= n; ++i)
	{
		const double t = (double)i / n;
		const double u = 1.0 - t;
		const double k0 = u * u * u;
		const double k1 = 3.0 * u * u * t;
		const double k2 = 3.0 * u * t * t;
		const double k3 = t * t * t;
		add_point(c, k0 * p0.x + k1 * p1.x + k2 * p2.x + k3 * p3.x, k0 * p0.y + k1 * p1.y + k2 * p2.y + k3 * p3.y,
		          false);
	}
}

/* An elliptical arc from its ends, as SVG gives it. */
static void add_arc(svg_canvas* c, double scale, svg_point p0, double rx, double ry, double turn, bool large,
                    bool sweep, svg_point p1)
{
	rx = fabs(rx);
	ry = fabs(ry);
	if (rx < 1e-9 || ry < 1e-9 || (p0.x == p1.x && p0.y == p1.y))
	{
		add_point(c, p1.x, p1.y, false);
		return;
	}
	const double phi = turn * SVG_PI / 180.0;
	const double cs = cos(phi);
	const double sn = sin(phi);
	const double hx = (p0.x - p1.x) / 2.0;
	const double hy = (p0.y - p1.y) / 2.0;
	const double x = cs * hx + sn * hy;
	const double y = -sn * hx + cs * hy;
	const double fit = x * x / (rx * rx) + y * y / (ry * ry);
	if (fit > 1.0)
	{
		rx *= sqrt(fit);
		ry *= sqrt(fit);
	}
	const double den = rx * rx * y * y + ry * ry * x * x;
	const double num = rx * rx * ry * ry - den;
	const double k = (den > 0.0 && num > 0.0 ? sqrt(num / den) : 0.0) * (large == sweep ? -1.0 : 1.0);
	const double cx1 = k * rx * y / ry;
	const double cy1 = -k * ry * x / rx;
	const double cx = cs * cx1 - sn * cy1 + (p0.x + p1.x) / 2.0;
	const double cy = sn * cx1 + cs * cy1 + (p0.y + p1.y) / 2.0;
	const double start = atan2((y - cy1) / ry, (x - cx1) / rx);
	double span = atan2((-y - cy1) / ry, (-x - cx1) / rx) - start;
	if (sweep && span < 0.0)
	{
		span += 2.0 * SVG_PI;
	}
	else if (!sweep && span > 0.0)
	{
		span -= 2.0 * SVG_PI;
	}
	const int32_t n = pieces(fabs(span) * fmax(rx, ry), scale);
	for (int32_t i = 1; i < n; ++i)
	{
		const double t = start + span * i / n;
		const double ex = rx * cos(t);
		const double ey = ry * sin(t);
		add_point(c, cs * ex - sn * ey + cx, sn * ex + cs * ey + cy, false);
	}
	add_point(c, p1.x, p1.y, false);
}

static bool next_flag(dd_string s, size_t* at, bool* out)
{
	while (*at < s.len && (is_blank(s.p[*at]) || s.p[*at] == ','))
	{
		++*at;
	}
	if (*at >= s.len || (s.p[*at] != '0' && s.p[*at] != '1'))
	{
		return false;
	}
	*out = s.p[(*at)++] == '1';
	return true;
}

static void add_path(svg_canvas* c, double scale, dd_string d)
{
	size_t at = 0;
	uint8_t command = 0;
	uint8_t before = 0;
	svg_point p = {0};
	svg_point first = {0};
	svg_point handle = {0};
	bool open = false;
	while (c->budget > 0)
	{
		while (at < d.len && (is_blank(d.p[at]) || d.p[at] == ','))
		{
			++at;
		}
		if (at >= d.len)
		{
			return;
		}
		const uint8_t ch = d.p[at];
		if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))
		{
			command = ch;
			++at;
		}
		else if (command == 0 || lower_of(command) == 'z')
		{
			return;
		}
		const uint8_t kind = lower_of(command);
		const bool relative = command >= 'a';
		const double ox = relative ? p.x : 0.0;
		const double oy = relative ? p.y : 0.0;
		if (kind == 'z')
		{
			close_contour(c);
			p = first;
			open = false;
			before = kind;
			continue;
		}
		const int32_t wanted = kind == 'h' || kind == 'v'                  ? 1
		                       : kind == 'm' || kind == 'l' || kind == 't' ? 2
		                       : kind == 'a'                               ? 3
		                       : kind == 's' || kind == 'q'                ? 4
		                       : kind == 'c'                               ? 6
		                                                                   : 0;
		double v[6] = {0};
		if (wanted == 0)
		{
			return;
		}
		for (int32_t i = 0; i < wanted; ++i)
		{
			if (!next_number(d, &at, &v[i]))
			{
				return;
			}
		}
		if (kind == 'm')
		{
			p = (svg_point){within(ox + v[0]), within(oy + v[1])};
			first = p;
			add_point(c, p.x, p.y, true);
			open = true;
			/* Further pairs are lines. */
			command = relative ? 'l' : 'L';
			before = kind;
			continue;
		}
		if (!open)
		{
			add_point(c, p.x, p.y, true);
			first = p;
			open = true;
		}
		const bool smooth = (kind == 's' && (before == 'c' || before == 's')) ||
		                    (kind == 't' && (before == 'q' || before == 't'));
		const svg_point mirrored = smooth ? (svg_point){2.0 * p.x - handle.x, 2.0 * p.y - handle.y} : p;
		svg_point to = p;
		switch (kind)
		{
		case 'h': to.x = ox + v[0]; break;
		case 'v': to.y = oy + v[0]; break;
		case 'l': to = (svg_point){ox + v[0], oy + v[1]}; break;
		case 'c':
		case 's':
		{
			const int32_t k = kind == 'c' ? 2 : 0;
			const svg_point one = kind == 'c' ? (svg_point){ox + v[0], oy + v[1]} : mirrored;
			handle = (svg_point){ox + v[k], oy + v[k + 1]};
			to = (svg_point){ox + v[k + 2], oy + v[k + 3]};
			add_cubic(c, scale, p, one, handle, to);
			break;
		}
		case 'q':
		case 't':
		{
			handle = kind == 'q' ? (svg_point){ox + v[0], oy + v[1]} : mirrored;
			to = kind == 'q' ? (svg_point){ox + v[2], oy + v[3]} : (svg_point){ox + v[0], oy + v[1]};
			add_cubic(c, scale, p, (svg_point){p.x + (handle.x - p.x) * 2.0 / 3.0, p.y + (handle.y - p.y) * 2.0 / 3.0},
			          (svg_point){to.x + (handle.x - to.x) * 2.0 / 3.0, to.y + (handle.y - to.y) * 2.0 / 3.0}, to);
			break;
		}
		case 'a':
		{
			bool large = false;
			bool sweep = false;
			double x = 0.0;
			double y = 0.0;
			if (!next_flag(d, &at, &large) || !next_flag(d, &at, &sweep) || !next_number(d, &at, &x) ||
			    !next_number(d, &at, &y))
			{
				return;
			}
			to = (svg_point){within(ox + x), within(oy + y)};
			add_arc(c, scale, p, v[0], v[1], v[2], large, sweep, to);
			break;
		}
		default: return;
		}
		to = (svg_point){within(to.x), within(to.y)};
		if (kind == 'h' || kind == 'v' || kind == 'l')
		{
			add_point(c, to.x, to.y, false);
		}
		p = to;
		before = kind;
	}
}

static void add_ellipse(svg_canvas* c, double scale, double cx, double cy, double rx, double ry)
{
	if (rx > 0.0 && ry > 0.0)
	{
		add_point(c, cx + rx, cy, true);
		add_arc(c, scale, (svg_point){cx + rx, cy}, rx, ry, 0.0, false, true, (svg_point){cx - rx, cy});
		add_arc(c, scale, (svg_point){cx - rx, cy}, rx, ry, 0.0, false, true, (svg_point){cx + rx, cy});
		close_contour(c);
	}
}

static void add_shape(svg_canvas* c, const svg_state* st, const svg_tag* tag)
{
	const double scale = scale_of(st->m);
	const dd_string a = tag->attributes;
	const double diagonal = hypot(st->view_w, st->view_h) / sqrt(2.0);
	c->point_count = 0;
	c->budget -= (int64_t)a.len;
	if (same(tag->name, "path"))
	{
		dd_string d = attribute(a, "d");
		add_path(c, scale, d);
	}
	else if (same(tag->name, "rect"))
	{
		const double x = length_of(attribute(a, "x"), st->view_w, 0.0);
		const double y = length_of(attribute(a, "y"), st->view_h, 0.0);
		const double w = length_of(attribute(a, "width"), st->view_w, 0.0);
		const double h = length_of(attribute(a, "height"), st->view_h, 0.0);
		double rx = length_of(attribute(a, "rx"), st->view_w, -1.0);
		double ry = length_of(attribute(a, "ry"), st->view_h, -1.0);
		rx = rx < 0.0 ? fmax(0.0, ry) : rx;
		ry = ry < 0.0 ? rx : ry;
		rx = fmin(rx, w / 2.0);
		ry = fmin(ry, h / 2.0);
		if (w > 0.0 && h > 0.0)
		{
			add_point(c, x + rx, y, true);
			add_point(c, x + w - rx, y, false);
			if (rx > 0.0 && ry > 0.0)
			{
				add_arc(c, scale, (svg_point){x + w - rx, y}, rx, ry, 0.0, false, true, (svg_point){x + w, y + ry});
			}
			add_point(c, x + w, y + h - ry, false);
			if (rx > 0.0 && ry > 0.0)
			{
				add_arc(c, scale, (svg_point){x + w, y + h - ry}, rx, ry, 0.0, false, true,
				        (svg_point){x + w - rx, y + h});
			}
			add_point(c, x + rx, y + h, false);
			if (rx > 0.0 && ry > 0.0)
			{
				add_arc(c, scale, (svg_point){x + rx, y + h}, rx, ry, 0.0, false, true, (svg_point){x, y + h - ry});
			}
			add_point(c, x, y + ry, false);
			if (rx > 0.0 && ry > 0.0)
			{
				add_arc(c, scale, (svg_point){x, y + ry}, rx, ry, 0.0, false, true, (svg_point){x + rx, y});
			}
			close_contour(c);
		}
	}
	else if (same(tag->name, "circle"))
	{
		const double r = length_of(attribute(a, "r"), diagonal, 0.0);
		add_ellipse(c, scale, length_of(attribute(a, "cx"), st->view_w, 0.0),
		            length_of(attribute(a, "cy"), st->view_h, 0.0), r, r);
	}
	else if (same(tag->name, "ellipse"))
	{
		add_ellipse(c, scale, length_of(attribute(a, "cx"), st->view_w, 0.0),
		            length_of(attribute(a, "cy"), st->view_h, 0.0), length_of(attribute(a, "rx"), st->view_w, 0.0),
		            length_of(attribute(a, "ry"), st->view_h, 0.0));
	}
	else if (same(tag->name, "line"))
	{
		add_point(c, length_of(attribute(a, "x1"), st->view_w, 0.0), length_of(attribute(a, "y1"), st->view_h, 0.0),
		          true);
		add_point(c, length_of(attribute(a, "x2"), st->view_w, 0.0), length_of(attribute(a, "y2"), st->view_h, 0.0),
		          false);
	}
	else
	{
		const dd_string points = attribute(a, "points");
		size_t at = 0;
		double x = 0.0;
		double y = 0.0;
		bool start = true;
		while (c->budget > 0 && next_number(points, &at, &x) && next_number(points, &at, &y))
		{
			add_point(c, x, y, start);
			start = false;
		}
		if (same(tag->name, "polygon"))
		{
			close_contour(c);
		}
	}
}

/* ---- Filling ------------------------------------------------------------------------------------------------- */

static void add_edge(svg_canvas* c, svg_point p, svg_point q)
{
	if (p.y == q.y || (p.y >= c->height && q.y >= c->height) || (p.y <= 0.0 && q.y <= 0.0))
	{
		return;
	}
	if (!grow(c->alloc, (void**)&c->edges, &c->edge_cap, c->edge_count + 1, sizeof *c->edges, SVG_MAX_EDGES))
	{
		c->budget = 0;
		return;
	}
	c->budget -= 4;
	c->edges[c->edge_count++] = p.y < q.y ? (svg_edge){p.x, p.y, q.x, q.y, 1} : (svg_edge){q.x, q.y, p.x, p.y, -1};
}

static int edge_order(const void* a, const void* b)
{
	const double ya = ((const svg_edge*)a)->y0;
	const double yb = ((const svg_edge*)b)->y0;
	return ya < yb ? -1 : ya > yb ? 1 : 0;
}

static int crossing_order(const void* a, const void* b)
{
	const double xa = ((const svg_crossing*)a)->x;
	const double xb = ((const svg_crossing*)b)->x;
	return xa < xb ? -1 : xa > xb ? 1 : 0;
}

/* Adds the pixels from x0 to x1 of one sample row, partly covered ones by how much. */
static void cover(svg_canvas* c, double x0, double x1)
{
	x0 = x0 < 0.0 ? 0.0 : x0;
	x1 = x1 > c->width ? c->width : x1;
	if (x1 <= x0)
	{
		return;
	}
	const int32_t first = (int32_t)x0;
	const int32_t last = (int32_t)x1;
	const float each = 1.0f / SVG_SAMPLES;
	if (first == last)
	{
		c->coverage[first] += (float)(x1 - x0) * each;
		return;
	}
	c->coverage[first] += (float)(first + 1 - x0) * each;
	for (int32_t x = first + 1; x < last; ++x)
	{
		c->coverage[x] += each;
	}
	if (last < c->width)
	{
		c->coverage[last] += (float)(x1 - last) * each;
	}
	c->budget -= (last - first) / 8;
}

static void paint_row(svg_canvas* c, int32_t y, const svg_paint* paint, double alpha)
{
	uint8_t* row = c->pixels + (size_t)y * c->stride;
	for (int32_t x = 0; x < c->width; ++x)
	{
		const float covered = c->coverage[x];
		if (covered <= 0.002f)
		{
			continue;
		}
		const float a = (covered > 1.0f ? 1.0f : covered) * (float)alpha;
		const float keep = 1.0f - a;
		uint8_t* px = row + (size_t)x * 4;
		px[0] = (uint8_t)(px[0] * keep + paint->b * a + 0.5f);
		px[1] = (uint8_t)(px[1] * keep + paint->g * a + 0.5f);
		px[2] = (uint8_t)(px[2] * keep + paint->r * a + 0.5f);
		px[3] = (uint8_t)(px[3] * keep + 255.0f * a + 0.5f);
	}
}

/* Fills the edges gathered, and forgets them. */
static void fill_edges(svg_canvas* c, bool evenodd, const svg_paint* paint, double opacity)
{
	const size_t count = c->edge_count;
	const double alpha = paint->alpha * opacity;
	c->edge_count = 0;
	if (count == 0 || paint->none || alpha <= 0.0 ||
	    !grow(c->alloc, (void**)&c->active, &c->active_cap, count, sizeof *c->active, SVG_MAX_EDGES) ||
	    !grow(c->alloc, (void**)&c->crossings, &c->crossing_cap, count, sizeof *c->crossings, SVG_MAX_EDGES))
	{
		return;
	}
	c->drew = true;
	qsort(c->edges, count, sizeof *c->edges, edge_order);
	size_t next = 0;
	size_t active = 0;
	const double top = c->edges[0].y0;
	for (int32_t y = top > 0.0 ? (int32_t)top : 0; y < c->height && c->budget > 0; ++y)
	{
		while (next < count && c->edges[next].y0 < y + 1)
		{
			c->active[active++] = (uint32_t)next++;
		}
		size_t kept = 0;
		for (size_t i = 0; i < active; ++i)
		{
			if (c->edges[c->active[i]].y1 > y)
			{
				c->active[kept++] = c->active[i];
			}
		}
		active = kept;
		if (active == 0)
		{
			if (next >= count)
			{
				return;
			}
			continue;
		}
		c->budget -= (int64_t)active * SVG_SAMPLES * 2 + c->width / 4;
		memset(c->coverage, 0, (size_t)c->width * sizeof *c->coverage);
		for (int32_t s = 0; s < SVG_SAMPLES; ++s)
		{
			const double at = y + (s + 0.5) / SVG_SAMPLES;
			size_t n = 0;
			for (size_t i = 0; i < active; ++i)
			{
				const svg_edge* e = &c->edges[c->active[i]];
				if (e->y0 <= at && at < e->y1)
				{
					c->crossings[n].x = e->x0 + (e->x1 - e->x0) * (at - e->y0) / (e->y1 - e->y0);
					c->crossings[n++].dir = e->dir;
				}
			}
			qsort(c->crossings, n, sizeof *c->crossings, crossing_order);
			int32_t winding = 0;
			for (size_t i = 0; i + 1 < n; ++i)
			{
				winding += evenodd ? 1 : c->crossings[i].dir;
				if (evenodd ? (winding & 1) != 0 : winding != 0)
				{
					cover(c, c->crossings[i].x, c->crossings[i + 1].x);
				}
			}
		}
		paint_row(c, y, paint, alpha);
	}
}

static size_t contour_end(const svg_canvas* c, size_t from)
{
	size_t i = from;
	while (i < c->point_count && !(i > from && (c->starts[i] & 1)))
	{
		++i;
	}
	return i;
}

static void fill_path(svg_canvas* c, const svg_state* st)
{
	for (size_t from = 0; from < c->point_count;)
	{
		const size_t to = contour_end(c, from);
		const svg_point first = apply(st->m, c->points[from]);
		svg_point p = first;
		for (size_t i = from + 1; i < to; ++i)
		{
			const svg_point q = apply(st->m, c->points[i]);
			add_edge(c, p, q);
			p = q;
		}
		add_edge(c, p, first);
		from = to;
	}
	fill_edges(c, st->evenodd, &st->fill, st->opacity * st->fill_opacity);
}

/* A convex piece of a stroke, wound one way whatever way it was given, so that overlapping pieces join. */
static void add_piece(svg_canvas* c, svg_matrix m, const svg_point* p, int32_t n)
{
	svg_point q[16];
	double area = 0.0;
	for (int32_t i = 0; i < n; ++i)
	{
		q[i] = apply(m, p[i]);
	}
	for (int32_t i = 0; i < n; ++i)
	{
		const int32_t j = (i + 1) % n;
		area += q[i].x * q[j].y - q[j].x * q[i].y;
	}
	for (int32_t i = 0; i < n; ++i)
	{
		const int32_t j = (i + 1) % n;
		add_edge(c, area > 0.0 ? q[i] : q[j], area > 0.0 ? q[j] : q[i]);
	}
}

static void add_dot(svg_canvas* c, svg_matrix m, svg_point at, double r)
{
	svg_point p[16];
	for (int32_t i = 0; i < 16; ++i)
	{
		const double t = i * SVG_PI / 8.0;
		p[i] = (svg_point){at.x + r * cos(t), at.y + r * sin(t)};
	}
	add_piece(c, m, p, 16);
}

static void add_join(svg_canvas* c, const svg_state* st, svg_point a, svg_point p, svg_point b, double r)
{
	const double la = hypot(p.x - a.x, p.y - a.y);
	const double lb = hypot(b.x - p.x, b.y - p.y);
	if (la <= 0.0 || lb <= 0.0)
	{
		return;
	}
	const svg_point u = {(p.x - a.x) / la, (p.y - a.y) / la};
	const svg_point v = {(b.x - p.x) / lb, (b.y - p.y) / lb};
	const double cross = u.x * v.y - u.y * v.x;
	const double dot = u.x * v.x + u.y * v.y;
	if (fabs(cross) < 1e-6 && dot > 0.0)
	{
		return;
	}
	if (st->join == SVG_END_ROUND)
	{
		add_dot(c, st->m, p, r);
		return;
	}
	const double side = cross > 0.0 ? r : -r;
	svg_point piece[4] = {p, {p.x + u.y * side, p.y - u.x * side}, {p.x + v.y * side, p.y - v.x * side}, {0.0, 0.0}};
	/* A mitre is 1/cos(half the turn) half-widths long. */
	const double half = sqrt((1.0 + dot) / 2.0);
	if (st->join == SVG_END_PLAIN && half > 1e-6 && 1.0 / half <= st->miter)
	{
		const svg_point mid = {(u.y + v.y) * side / 2.0, -(u.x + v.x) * side / 2.0};
		const svg_point tip = {p.x + mid.x / (half * half), p.y + mid.y / (half * half)};
		piece[3] = piece[2];
		piece[2] = tip;
		add_piece(c, st->m, piece, 4);
		return;
	}
	add_piece(c, st->m, piece, 3);
}

static void stroke_path(svg_canvas* c, const svg_state* st)
{
	const double r = st->stroke_width / 2.0;
	if (st->stroke.none || !(r > 0.0))
	{
		return;
	}
	for (size_t from = 0; from < c->point_count && c->budget > 0;)
	{
		const size_t to = contour_end(c, from);
		/* Repeated points have no direction. */
		size_t n = from + 1;
		for (size_t i = from + 1; i < to; ++i)
		{
			if (c->points[i].x != c->points[n - 1].x || c->points[i].y != c->points[n - 1].y)
			{
				c->points[n++] = c->points[i];
			}
		}
		const bool closed = (c->starts[to - 1] & 2) != 0;
		if (closed && n > from + 1 && c->points[n - 1].x == c->points[from].x &&
		    c->points[n - 1].y == c->points[from].y)
		{
			--n;
		}
		const size_t count = n - from;
		const svg_point* p = c->points + from;
		if (count == 1 && st->cap == SVG_END_ROUND)
		{
			add_dot(c, st->m, p[0], r);
		}
		for (size_t i = 0; count > 1 && i < (closed ? count : count - 1); ++i)
		{
			svg_point a = p[i];
			svg_point b = p[(i + 1) % count];
			const double length = hypot(b.x - a.x, b.y - a.y);
			const double ux = (b.x - a.x) / length * r;
			const double uy = (b.y - a.y) / length * r;
			const bool starts = !closed && i == 0;
			const bool ends = !closed && i + 2 == count;
			if (st->cap == SVG_END_SQUARE)
			{
				a = starts ? (svg_point){a.x - ux, a.y - uy} : a;
				b = ends ? (svg_point){b.x + ux, b.y + uy} : b;
			}
			else if (st->cap == SVG_END_ROUND)
			{
				if (starts)
				{
					add_dot(c, st->m, a, r);
				}
				if (ends)
				{
					add_dot(c, st->m, b, r);
				}
			}
			const svg_point quad[4] = {{a.x - uy, a.y + ux},
			                           {b.x - uy, b.y + ux},
			                           {b.x + uy, b.y - ux},
			                           {a.x + uy, a.y - ux}};
			add_piece(c, st->m, quad, 4);
			if (!starts && count > 2)
			{
				add_join(c, st, p[(i + count - 1) % count], p[i], p[(i + 1) % count], r);
			}
		}
		from = to;
	}
	fill_edges(c, false, &st->stroke, st->opacity * st->stroke_opacity);
}

/* ---- Elements ------------------------------------------------------------------------------------------------ */

static bool is_shape(dd_string name)
{
	return same(name, "path") || same(name, "rect") || same(name, "circle") || same(name, "ellipse") ||
	       same(name, "line") || same(name, "polyline") || same(name, "polygon");
}

/* What is there to be referred to, or is not drawn here. */
static bool is_unseen(dd_string name)
{
	return same(name, "defs") || same(name, "symbol") || same(name, "clipPath") || same(name, "mask") ||
	       same(name, "linearGradient") || same(name, "radialGradient") || same(name, "pattern") ||
	       same(name, "marker") || same(name, "filter") || same(name, "style") || same(name, "script") ||
	       same(name, "title") || same(name, "desc") || same(name, "metadata") || same(name, "foreignObject") ||
	       same(name, "text");
}

static void draw_from(svg_canvas* c, size_t from, const svg_state* outer, bool one, int32_t uses);

static void draw_use(svg_canvas* c, const svg_state* st, const svg_tag* tag, int32_t uses)
{
	dd_string href = attribute(tag->attributes, "href");
	href = href.len ? href : attribute(tag->attributes, "xlink:href");
	size_t at = 0;
	svg_tag target;
	if (uses >= SVG_MAX_USE_DEPTH || href.len < 2 || href.p[0] != '#' ||
	    !find_id(c, slice_of(href, 1, href.len), &at, &target))
	{
		return;
	}
	svg_state inner = *st;
	inner.m = product(inner.m, moved(length_of(attribute(tag->attributes, "x"), st->view_w, 0.0),
	                                 length_of(attribute(tag->attributes, "y"), st->view_h, 0.0)));
	if (same(target.name, "symbol"))
	{
		const double w = length_of(attribute(tag->attributes, "width"), st->view_w, st->view_w);
		const double h = length_of(attribute(tag->attributes, "height"), st->view_h, st->view_h);
		inner.m = product(inner.m, view_matrix(target.attributes, w, h, &inner.view_w, &inner.view_h));
	}
	draw_from(c, at, &inner, true, uses + 1);
}

/* Draws from the tag at `from`: that one element, or all there is. */
static void draw_from(svg_canvas* c, size_t from, const svg_state* outer, bool one, int32_t uses)
{
	svg_state* stack = (svg_state*)dd_alloc(c->alloc, SVG_MAX_DEPTH * sizeof *stack);
	if (stack == NULL)
	{
		c->budget = 0;
		return;
	}
	stack[0] = *outer;
	/* Elements open, of which the deepest past the stack are not drawn. */
	int32_t depth = 0;
	bool first = true;
	svg_tag tag;
	while (c->budget > 0 && next_tag(c->text, from, &tag))
	{
		c->budget -= (int64_t)(tag.end - from) + 8;
		from = tag.end;
		if (tag.closing)
		{
			if (depth == 0 || (--depth == 0 && one))
			{
				break;
			}
			continue;
		}
		if (depth + 1 < SVG_MAX_DEPTH)
		{
			svg_state* st = &stack[depth + 1];
			*st = stack[depth];
			if (!st->hidden)
			{
				if (is_unseen(tag.name) && !(one && first))
				{
					st->hidden = true;
				}
				set_style(c, st, &tag);
				if (same(tag.name, "svg") && !(first && !one))
				{
					const double w = length_of(attribute(tag.attributes, "width"), st->view_w, st->view_w);
					const double h = length_of(attribute(tag.attributes, "height"), st->view_h, st->view_h);
					st->m = product(st->m, moved(length_of(attribute(tag.attributes, "x"), st->view_w, 0.0),
					                             length_of(attribute(tag.attributes, "y"), st->view_h, 0.0)));
					st->m = product(st->m, view_matrix(tag.attributes, w, h, &st->view_w, &st->view_h));
				}
				if (!st->hidden && is_shape(tag.name))
				{
					add_shape(c, st, &tag);
					fill_path(c, st);
					stroke_path(c, st);
				}
				else if (!st->hidden && same(tag.name, "use"))
				{
					draw_use(c, st, &tag, uses);
				}
			}
		}
		first = false;
		if (!tag.empty)
		{
			++depth;
			if (same(tag.name, "style") || same(tag.name, "script"))
			{
				from = find_from(c->text, from, "</");
			}
		}
		else if (depth == 0 && one)
		{
			break;
		}
	}
	dd_free(c->alloc, stack, SVG_MAX_DEPTH * sizeof *stack);
}

static bool root_of(dd_string text, svg_tag* tag, size_t* at)
{
	size_t from = 0;
	while (next_tag(text, from, tag))
	{
		if (!tag->closing && same(tag->name, "svg"))
		{
			*at = from;
			return true;
		}
		from = tag->end;
	}
	return false;
}

bool pt_svg_size(dd_string text, wv_size* size)
{
	svg_tag tag;
	size_t at = 0;
	if (!root_of(text, &tag, &at))
	{
		return false;
	}
	const dd_string w = attribute(tag.attributes, "width");
	const dd_string h = attribute(tag.attributes, "height");
	/* A percentage has nothing to be of. */
	double width = length_of(w, 0.0, 0.0);
	double height = length_of(h, 0.0, 0.0);
	double view_w = 0.0;
	double view_h = 0.0;
	(void)view_matrix(tag.attributes, 0.0, 0.0, &view_w, &view_h);
	const bool shaped = view_w > 0.0 && view_h > 0.0;
	if (width <= 0.0)
	{
		width = height > 0.0 && shaped ? height * view_w / view_h : view_w;
	}
	if (height <= 0.0)
	{
		height = width > 0.0 && shaped ? width * view_h / view_w : view_h;
	}
	width = width > 0.0 ? width : 300.0;
	height = height > 0.0 ? height : 150.0;
	size->width = width < 1.0 ? 1 : width >= 2048.0 ? 2048 : (int)(width + 0.5);
	size->height = height < 1.0 ? 1 : height >= 2048.0 ? 2048 : (int)(height + 0.5);
	return true;
}

pt_svg_kind pt_svg_kind_of(dd_string text)
{
	pt_svg_kind kind = PT_SVG_EMPTY;
	size_t from = 0;
	svg_tag tag;
	while (next_tag(text, from, &tag))
	{
		from = tag.end;
		if (!tag.closing && (is_shape(tag.name) || same(tag.name, "use")))
		{
			return PT_SVG_SHAPES;
		}
		if (!tag.closing && (same(tag.name, "text") || same(tag.name, "image") || same(tag.name, "foreignObject")))
		{
			kind = PT_SVG_UNDRAWABLE;
		}
	}
	return kind;
}

bool pt_svg_draw(dd_string text, const dd_allocator* alloc, uint8_t* pixels, size_t stride, int32_t width,
                 int32_t height)
{
	for (int32_t y = 0; y < height; ++y)
	{
		memset(pixels + (size_t)y * stride, 0, (size_t)width * 4);
	}
	svg_tag root;
	size_t at = 0;
	wv_size size = {0, 0};
	if (width <= 0 || height <= 0 || !root_of(text, &root, &at) || !pt_svg_size(text, &size))
	{
		return false;
	}
	svg_canvas* c = (svg_canvas*)dd_alloc(alloc, sizeof *c);
	if (c == NULL)
	{
		return false;
	}
	memset(c, 0, sizeof *c);
	c->alloc = alloc;
	c->text = text;
	c->pixels = pixels;
	c->stride = stride;
	c->width = width;
	c->height = height;
	c->budget = SVG_BUDGET;
	/* One over: a span may end at the right edge. */
	c->coverage = (float*)dd_alloc(alloc, ((size_t)width + 1) * sizeof *c->coverage);
	if (c->coverage != NULL)
	{
		read_rules(c);
		svg_state st;
		memset(&st, 0, sizeof st);
		st.color.alpha = 1.0;
		st.fill.alpha = 1.0;
		st.stroke.none = true;
		st.stroke.alpha = 1.0;
		st.opacity = 1.0;
		st.fill_opacity = 1.0;
		st.stroke_opacity = 1.0;
		st.stroke_width = 1.0;
		st.miter = 4.0;
		st.m = attribute(root.attributes, "viewBox").len
		           ? view_matrix(root.attributes, width, height, &st.view_w, &st.view_h)
		           : (svg_matrix){(double)width / size.width, 0.0, 0.0, (double)height / size.height, 0.0, 0.0};
		if (!(st.view_w > 0.0))
		{
			st.view_w = size.width;
			st.view_h = size.height;
		}
		draw_from(c, at, &st, false, 0);
		dd_free(alloc, c->coverage, ((size_t)width + 1) * sizeof *c->coverage);
	}
	for (int32_t y = 0; y < height; ++y)
	{
		uint8_t* px = pixels + (size_t)y * stride;
		for (int32_t x = 0; x < width; ++x, px += 4)
		{
			for (int32_t k = 0; px[3] != 0 && px[3] != 255 && k < 3; ++k)
			{
				const int32_t v = (px[k] * 255 + px[3] / 2) / px[3];
				px[k] = (uint8_t)(v > 255 ? 255 : v);
			}
		}
	}
	const bool drew = c->drew;
	if (c->points != NULL)
	{
		dd_free(alloc, c->points, c->point_cap * sizeof *c->points);
	}
	if (c->starts != NULL)
	{
		dd_free(alloc, c->starts, c->starts_cap);
	}
	if (c->edges != NULL)
	{
		dd_free(alloc, c->edges, c->edge_cap * sizeof *c->edges);
	}
	if (c->active != NULL)
	{
		dd_free(alloc, c->active, c->active_cap * sizeof *c->active);
	}
	if (c->crossings != NULL)
	{
		dd_free(alloc, c->crossings, c->crossing_cap * sizeof *c->crossings);
	}
	dd_free(alloc, c, sizeof *c);
	return drew;
}
