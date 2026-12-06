// computed_style.cpp - Computing an element's style: every property's computed value, from its parent's and the
// declarations that won the cascade for it, which were parsed when their stylesheets were. Only the properties an
// element declares are visited; the rest keep their initial or inherited values. An element styled by the same
// declarations as its previous sibling shares that sibling's style.

#include "pch.h"
#include "element.h"
#include "document.h"

namespace webvis
{
	namespace
	{
		computed_style make_initial()
		{
			computed_style style;
			// An element no rule styles has no font until it is styled; a text node takes its parent's.
			style.font_size = 0;
			style.width.fromString("auto", "auto");
			style.height.fromString("auto", "auto");
			// auto: no minimum, except the automatic minimum of a flex item.
			style.min_width.fromString("auto", "auto");
			style.min_height.fromString("0");
			style.max_width.fromString("none", "none");
			style.max_height.fromString("none", "none");
			for (auto* offset : {&style.offsets.left, &style.offsets.right, &style.offsets.top, &style.offsets.bottom})
				offset->fromString("auto", "auto");
			for (auto* edge : {&style.margins.left, &style.margins.right, &style.margins.top, &style.margins.bottom,
			                   &style.padding.left, &style.padding.right, &style.padding.top, &style.padding.bottom})
				edge->fromString("0");
			for (auto* side : {&style.borders.left, &style.borders.right, &style.borders.top, &style.borders.bottom})
				side->width.set_value(0, css_units_px);
			for (auto* corner : {&style.borders.radius.top_left_x, &style.borders.radius.top_left_y,
			                     &style.borders.radius.top_right_x, &style.borders.radius.top_right_y,
			                     &style.borders.radius.bottom_right_x, &style.borders.radius.bottom_right_y,
			                     &style.borders.radius.bottom_left_x, &style.borders.radius.bottom_left_y})
				corner->fromString("0");
			style.bg.m_position.x.set_value(0, css_units_percentage);
			style.bg.m_position.y.set_value(0, css_units_percentage);
			style.bg.m_position.width.predef(background_size_auto);
			style.bg.m_position.height.predef(background_size_auto);
			style.flex_basis.fromString("auto", "auto");
			style.row_gap.fromString("normal", "normal");
			style.column_gap.fromString("normal", "normal");
			return style;
		}

		int font_weight_of(const css_value& value, const int parent)
		{
			if (value.type == css_value::kind::number) return static_cast<int>(value.number);
			// Relative to the parent's weight, as CSS Fonts 4 tabulates them.
			if (value.type == css_value::kind::keyword && value.keyword == 0)
				return parent < 350 ? 400 : parent < 550 ? 700 : 900;
			if (value.type == css_value::kind::keyword && value.keyword == 1)
				return parent < 550 ? 100 : parent < 750 ? 400 : 700;
			return parent;
		}

		// "left top", "50% 2em", "center": the position of a background image, which defaults to the top left.
		void parse_background_position(const std::string& text, css_position& position)
		{
			const auto parts = split_string(text, " \t");
			if (parts.empty())
			{
				position.x.set_value(0, css_units_percentage);
				position.y.set_value(0, css_units_percentage);
				return;
			}
			if (parts.size() == 1)
			{
				if (value_in_list(parts[0], "top;bottom;center") && !value_in_list(parts[0], "left;right"))
				{
					position.y.fromString(parts[0], "top;bottom;center");
					position.x.set_value(50, css_units_percentage);
				}
				else
				{
					position.x.fromString(parts[0], "left;right;center");
					position.y.set_value(50, css_units_percentage);
				}
				if (value_in_list(parts[0], "center")) position.x.fromString(parts[0], "left;right;center");
			}
			else
			{
				const bool swapped = value_in_list(parts[0], "top;bottom") ||
				                     (!value_in_list(parts[0], "left;right") && value_in_list(parts[1], "left;right"));
				position.x.fromString(swapped ? parts[1] : parts[0], "left;right;center");
				position.y.fromString(swapped ? parts[0] : parts[1], "top;bottom;center");
			}
			for (auto* axis : {&position.x, &position.y})
			{
				if (!axis->is_predefined()) continue;
				switch (axis->predef())
				{
				case 0: axis->set_value(0, css_units_percentage); break;
				case 1: axis->set_value(100, css_units_percentage); break;
				default: axis->set_value(50, css_units_percentage); break;
				}
			}
		}

		void parse_background_size(const std::string& text, css_position& position)
		{
			const auto parts = split_string(text, " \t");
			if (parts.empty())
			{
				position.width.predef(background_size_auto);
				position.height.predef(background_size_auto);
				return;
			}
			position.width.fromString(parts[0], background_size_strings);
			if (parts.size() > 1) position.height.fromString(parts[1], background_size_strings);
			else position.height.predef(background_size_auto);
		}

		constexpr int font_size_table[8][7] = {
			// clang-format off
			{9, 9, 9, 9, 11, 14, 18},
			{9, 9, 9, 10, 12, 15, 20},
			{9, 9, 9, 11, 13, 17, 22},
			{9, 9, 10, 12, 14, 18, 24},
			{9, 9, 10, 13, 16, 20, 26},
			{9, 9, 11, 14, 17, 21, 28},
			{9, 10, 12, 15, 17, 23, 30},
			{9, 10, 13, 16, 18, 24, 32}
			// clang-format on
		};

		// The font size a declared value gives, from the parent's and the document's default. inherit, and
		// anything this engine cannot read, keep the parent's.
		int font_size_of(const css_value* value, const int parent, const int default_size, const document& doc)
		{
			if (!value || value->type == css_value::kind::inherit || value->type == css_value::kind::unset ||
			    (value->type != css_value::kind::length && value->type != css_value::kind::initial))
				return parent;
			auto size = value->length;
			if (value->type == css_value::kind::initial) size.predef(font_size_medium);
			if (size.is_calc())
			{
				// em and percentages in a font size are the parent's.
				return std::max(1, doc.cvt_units(size, parent, parent));
			}
			if (size.is_predefined() && (size.predef() == font_size_smaller || size.predef() == font_size_larger))
			{
				// The relative keywords scale the parent's size by the 1.2 ratio between neighbouring absolute
				// keywords, not the document default.
				return size.predef() == font_size_smaller ? std::max(1, round_d(parent / 1.2)) : round_d(parent * 1.2);
			}
			if (size.is_predefined())
			{
				const int row = default_size - 9;
				if (row >= 0 && row <= 7)
				{
					return size.predef() >= font_size_xx_small && size.predef() <= font_size_xx_large
					           ? font_size_table[row][size.predef()]
					           : default_size;
				}
				switch (size.predef())
				{
				case font_size_xx_small: return default_size * 3 / 5;
				case font_size_x_small: return default_size * 3 / 4;
				case font_size_small: return default_size * 8 / 9;
				case font_size_large: return default_size * 6 / 5;
				case font_size_x_large: return default_size * 3 / 2;
				case font_size_xx_large: return default_size * 2;
				default: return default_size;
				}
			}
			if (size.units() == css_units_percentage) return size.calc_percent(parent);
			if (size.units() == css_units_none) return parent;
			return doc.cvt_units(size, parent);
		}
	}

	const computed_style& computed_style::initial()
	{
		return *shared_initial();
	}

	const std::shared_ptr<const computed_style>& computed_style::shared_initial()
	{
		static const auto style = std::make_shared<const computed_style>(make_initial());
		return style;
	}

	style_change compare_styles(const computed_style& before, const computed_style& after, bool& fonts)
	{
		fonts = false;
		if (&before == &after) return style_change::none;

		const auto& a = before.inherited;
		const auto& b = after.inherited;
		if (before.display != after.display || before.content != after.content ||
		    a.list_style_type != b.list_style_type || a.list_style_position != b.list_style_position ||
		    a.list_style_image != b.list_style_image || a.white_space != b.white_space ||
		    a.text_transform != b.text_transform || a.caption_side != b.caption_side)
		{
			return style_change::boxes;
		}

		fonts = before.font != after.font || before.font_size != after.font_size;

		const auto border_widths = [](const css_borders& x, const css_borders& y)
		{
			return x.left.width == y.left.width && x.right.width == y.right.width && x.top.width == y.top.width &&
			       x.bottom.width == y.bottom.width;
		};
		const bool same_layout = before.line_height == after.line_height &&
		                         before.line_height_normal == after.line_height_normal &&
		                         a.text_align == b.text_align && a.text_indent == b.text_indent &&
		                         a.border_collapse == b.border_collapse && a.border_spacing_x == b.border_spacing_x &&
		                         a.border_spacing_y == b.border_spacing_y &&
		                         before.grid_container == after.grid_container && before.flow_root == after.flow_root &&
		                         before.position == after.position && before.float_side == after.float_side &&
		                         before.clear == after.clear && before.overflow == after.overflow &&
		                         before.box_sizing == after.box_sizing &&
		                         before.vertical_align == after.vertical_align && before.width == after.width &&
		                         before.height == after.height && before.min_width == after.min_width &&
		                         before.min_height == after.min_height && before.max_width == after.max_width &&
		                         before.max_height == after.max_height && before.offsets == after.offsets &&
		                         before.margins == after.margins && before.padding == after.padding &&
		                         border_widths(before.borders, after.borders) &&
		                         before.flex_direction == after.flex_direction && before.flex_wrap == after.flex_wrap &&
		                         before.justify_content == after.justify_content &&
		                         before.align_items == after.align_items && before.align_self == after.align_self &&
		                         before.flex_grow == after.flex_grow && before.flex_shrink == after.flex_shrink &&
		                         before.flex_basis == after.flex_basis && before.flex_gap == after.flex_gap &&
		                         before.row_gap == after.row_gap && before.column_gap == after.column_gap &&
		                         before.grid_template_columns == after.grid_template_columns &&
		                         before.grid_template_rows == after.grid_template_rows &&
		                         before.grid_template_areas == after.grid_template_areas &&
		                         before.grid_auto_columns == after.grid_auto_columns &&
		                         before.grid_auto_rows == after.grid_auto_rows &&
		                         before.grid_row_start == after.grid_row_start &&
		                         before.grid_row_end == after.grid_row_end &&
		                         before.grid_column_start == after.grid_column_start &&
		                         before.grid_column_end == after.grid_column_end &&
		                         before.border_spacing_x == after.border_spacing_x &&
		                         before.border_spacing_y == after.border_spacing_y;
		return same_layout ? style_change::paint : style_change::layout;
	}

	std::shared_ptr<const computed_style> anonymous_style(document& doc,
	                                                      const std::shared_ptr<const computed_style>& parent,
	                                                      const style_display display)
	{
		auto& entry = doc.m_anonymous_styles[{parent.get(), static_cast<int>(display)}];
		if (entry.style) return entry.style;

		auto cs = std::make_shared<computed_style>(computed_style::initial());
		cs->inherited = parent->inherited;
		cs->custom_properties = parent->custom_properties;
		cs->font_size = parent->font_size;
		cs->font = parent->font;
		cs->font_metrics = parent->font_metrics;
		cs->line_height = parent->line_height;
		cs->line_height_normal = parent->line_height_normal;
		cs->display = display;
		for (auto* side : {&cs->borders.left, &cs->borders.right, &cs->borders.top, &cs->borders.bottom})
			side->color = cs->inherited.color;
		// The entry holds the parent, so no other style can come to have its address while it is a key.
		entry = {parent, std::move(cs)};
		return entry.style;
	}

	namespace
	{
		// Keys of m_anonymous_styles beside the displays.
		constexpr int table_wrapper_key = -1;
		constexpr int table_box_key = -2;
	}

	std::shared_ptr<const computed_style> table_wrapper_style(document& doc,
	                                                          const std::shared_ptr<const computed_style>& table)
	{
		auto& entry = doc.m_anonymous_styles[{table.get(), table_wrapper_key}];
		if (entry.style) return entry.style;

		auto cs = std::make_shared<computed_style>(*anonymous_style(doc, table, display_block));
		cs->margins = table->margins;
		cs->float_side = table->float_side;
		cs->clear = table->clear;
		cs->position = table->position;
		cs->offsets = table->offsets;
		cs->z_index = table->z_index;
		entry = {table, std::move(cs)};
		return entry.style;
	}

	std::shared_ptr<const computed_style> table_box_style(document& doc,
	                                                      const std::shared_ptr<const computed_style>& table)
	{
		auto& entry = doc.m_anonymous_styles[{table.get(), table_box_key}];
		if (entry.style) return entry.style;

		const auto& initial = computed_style::initial();
		auto cs = std::make_shared<computed_style>(*table);
		cs->margins = initial.margins;
		cs->float_side = float_none;
		cs->clear = clear_none;
		cs->position = element_position_static;
		cs->offsets = initial.offsets;
		cs->z_index = 0;
		entry = {table, std::move(cs)};
		return entry.style;
	}

	namespace
	{
		struct style_eval_ctx
		{
			document& doc;
			const declared_values& declared;
			computed_style& cs;
			const computed_style* parent;
			int font_size;
			bool (&border_color_set)[4];
			bool& display_declared;
			bool& masked;

			css_length resolve(css_length length) const
			{
				doc.cvt_units(length, font_size);
				return length;
			}

			template <typename T>
			static T keyword_of(const css_value& v, const T fallback)
			{
				return v.type == css_value::kind::keyword && v.keyword >= 0 ? static_cast<T>(v.keyword) : fallback;
			}

			template <typename T>
			void own(T computed_style::* field, const css_value& v, const T& value) const
			{
				const auto k = v.type;
				if (k == css_value::kind::inherit) cs.*field = parent ? parent->*field : computed_style::initial().*field;
				else if (k != css_value::kind::initial && k != css_value::kind::unset) cs.*field = value;
			}

			void own_length(css_length& field, const css_length& parent_value, const css_value& v) const
			{
				if (v.type == css_value::kind::inherit) field = parent ? parent_value : field;
				else if (v.type == css_value::kind::length) field = resolve(v.length);
			}
		};

		bool apply_inherited_property(const style_eval_ctx& ctx, const prop_id id, const css_value& v,
		                              const std::string_view text)
		{
			auto& inherited = ctx.cs.inherited;
			const auto kind = v.type;
			const bool initial = kind == css_value::kind::initial;
			const bool inherit = kind == css_value::kind::inherit;
			const bool unset = kind == css_value::kind::unset;

			switch (id)
			{
			case prop_id::color:
				if (initial) inherited.color = ctx.doc.get_def_color();
				else if (kind == css_value::kind::color) inherited.color = v.color;
				return true;
			case prop_id::font_family:
				if (initial) inherited.font_family.clear();
				else if (kind == css_value::kind::text) inherited.font_family = std::string(text);
				return true;
			case prop_id::font_weight:
				if (initial) inherited.font_weight = 400;
				else inherited.font_weight = font_weight_of(v, inherited.font_weight);
				return true;
			case prop_id::font_style:
				if (initial) inherited.font_style = "normal";
				else if (kind == css_value::kind::keyword) inherited.font_style = v.keyword == 1 ? "italic" : "normal";
				return true;
			case prop_id::text_decoration:
				if (initial) inherited.text_decoration = "none";
				else if (kind == css_value::kind::text) inherited.text_decoration = std::string(text);
				return true;
			case prop_id::line_height:
				if (initial || (kind == css_value::kind::length && v.length.is_predefined()))
				{
					inherited.line_height = line_height_kind::normal;
				}
				else if (kind == css_value::kind::length && !v.length.is_calc() && v.length.units() == css_units_none)
				{
					inherited.line_height = line_height_kind::number;
					inherited.line_height_value = v.length.val();
				}
				else if (kind == css_value::kind::length)
				{
					auto length = v.length;
					inherited.line_height = line_height_kind::pixels;
					inherited.line_height_value = static_cast<float>(ctx.doc.cvt_units(length, ctx.font_size, ctx.font_size));
				}
				return true;
			case prop_id::text_align:
				inherited.text_align = initial ? text_align_left : style_eval_ctx::keyword_of(v, inherited.text_align);
				return true;
			case prop_id::white_space:
				inherited.white_space = initial ? white_space_normal : style_eval_ctx::keyword_of(v, inherited.white_space);
				return true;
			case prop_id::visibility:
				inherited.visibility = initial ? visibility_visible : style_eval_ctx::keyword_of(v, inherited.visibility);
				return true;
			case prop_id::text_transform:
				inherited.text_transform =
					initial ? text_transform_none : style_eval_ctx::keyword_of(v, inherited.text_transform);
				return true;
			case prop_id::list_style_type:
				inherited.list_style_type =
					initial ? list_style_type_disc : style_eval_ctx::keyword_of(v, inherited.list_style_type);
				return true;
			case prop_id::list_style_position:
				inherited.list_style_position =
					initial ? list_style_position_outside : style_eval_ctx::keyword_of(v, inherited.list_style_position);
				return true;
			case prop_id::list_style_image:
				if (!inherit && !unset)
				{
					inherited.list_style_image = initial || is_equal(text, "none") ? std::string() : std::string(text);
					inherited.list_style_image_baseurl = std::string(ctx.declared.get(prop_id::list_style_image_baseurl));
				}
				return true;
			case prop_id::cursor:
				if (initial) inherited.cursor = "auto";
				else if (kind == css_value::kind::text) inherited.cursor = std::string(text);
				return true;
			case prop_id::text_indent:
				if (initial) inherited.text_indent.fromString("0", "0");
				else if (kind == css_value::kind::length) inherited.text_indent = ctx.resolve(v.length);
				return true;
			case prop_id::border_collapse:
				inherited.border_collapse =
					initial ? border_collapse_separate : style_eval_ctx::keyword_of(v, inherited.border_collapse);
				return true;
			case prop_id::caption_side:
				inherited.caption_side = initial ? caption_side_top : style_eval_ctx::keyword_of(v, inherited.caption_side);
				return true;
			case prop_id::potato_border_spacing_x:
				if (initial) inherited.border_spacing_x.set_value(0, css_units_px);
				else if (kind == css_value::kind::length) inherited.border_spacing_x = ctx.resolve(v.length);
				return true;
			case prop_id::potato_border_spacing_y:
				if (initial) inherited.border_spacing_y.set_value(0, css_units_px);
				else if (kind == css_value::kind::length) inherited.border_spacing_y = ctx.resolve(v.length);
				return true;
			default: return false;
			}
		}

		bool apply_box_property(const style_eval_ctx& ctx, const prop_id id, const css_value& v)
		{
			auto& cs = ctx.cs;
			const auto* parent = ctx.parent;
			const auto kind = v.type;
			const bool initial = kind == css_value::kind::initial;
			const bool inherit = kind == css_value::kind::inherit;
			const bool unset = kind == css_value::kind::unset;

			switch (id)
			{
			case prop_id::display:
				ctx.display_declared = true;
				if (inherit && parent)
				{
					cs.display = parent->display;
					cs.grid_container = parent->grid_container;
					cs.flow_root = parent->flow_root;
				}
				else if (kind == css_value::kind::keyword)
				{
					switch (v.keyword)
					{
					case css_display_grid: cs.display = display_block, cs.grid_container = true; break;
					case css_display_inline_grid: cs.display = display_inline_block, cs.grid_container = true; break;
					case css_display_flow_root: cs.display = display_block, cs.flow_root = true; break;
					case css_display_contents: cs.display = display_contents; break;
					default: cs.display = v.keyword >= 0 ? static_cast<style_display>(v.keyword) : display_inline;
					}
				}
				return true;
			case prop_id::position: ctx.own(&computed_style::position, v, style_eval_ctx::keyword_of(v, element_position_static)); return true;
			case prop_id::float_: ctx.own(&computed_style::float_side, v, style_eval_ctx::keyword_of(v, float_none)); return true;
			case prop_id::clear: ctx.own(&computed_style::clear, v, style_eval_ctx::keyword_of(v, clear_none)); return true;
			case prop_id::overflow: ctx.own(&computed_style::overflow, v, style_eval_ctx::keyword_of(v, overflow_visible)); return true;
			case prop_id::box_sizing: ctx.own(&computed_style::box_sizing, v, style_eval_ctx::keyword_of(v, box_sizing_content_box)); return true;
			case prop_id::vertical_align: ctx.own(&computed_style::vertical_align, v, style_eval_ctx::keyword_of(v, va_baseline)); return true;
			case prop_id::z_index: ctx.own(&computed_style::z_index, v, kind == css_value::kind::number ? static_cast<int>(v.number) : 0); return true;
			case prop_id::width: ctx.own_length(cs.width, parent ? parent->width : cs.width, v); return true;
			case prop_id::height: ctx.own_length(cs.height, parent ? parent->height : cs.height, v); return true;
			case prop_id::min_width: ctx.own_length(cs.min_width, parent ? parent->min_width : cs.min_width, v); return true;
			case prop_id::min_height: ctx.own_length(cs.min_height, parent ? parent->min_height : cs.min_height, v); return true;
			case prop_id::max_width: ctx.own_length(cs.max_width, parent ? parent->max_width : cs.max_width, v); return true;
			case prop_id::max_height: ctx.own_length(cs.max_height, parent ? parent->max_height : cs.max_height, v); return true;
			case prop_id::left: ctx.own_length(cs.offsets.left, parent ? parent->offsets.left : cs.offsets.left, v); return true;
			case prop_id::right: ctx.own_length(cs.offsets.right, parent ? parent->offsets.right : cs.offsets.right, v); return true;
			case prop_id::top: ctx.own_length(cs.offsets.top, parent ? parent->offsets.top : cs.offsets.top, v); return true;
			case prop_id::bottom: ctx.own_length(cs.offsets.bottom, parent ? parent->offsets.bottom : cs.offsets.bottom, v); return true;
			case prop_id::margin_left: ctx.own_length(cs.margins.left, parent ? parent->margins.left : cs.margins.left, v); return true;
			case prop_id::margin_right: ctx.own_length(cs.margins.right, parent ? parent->margins.right : cs.margins.right, v); return true;
			case prop_id::margin_top: ctx.own_length(cs.margins.top, parent ? parent->margins.top : cs.margins.top, v); return true;
			case prop_id::margin_bottom: ctx.own_length(cs.margins.bottom, parent ? parent->margins.bottom : cs.margins.bottom, v); return true;
			case prop_id::padding_left: ctx.own_length(cs.padding.left, parent ? parent->padding.left : cs.padding.left, v); return true;
			case prop_id::padding_right: ctx.own_length(cs.padding.right, parent ? parent->padding.right : cs.padding.right, v); return true;
			case prop_id::padding_top: ctx.own_length(cs.padding.top, parent ? parent->padding.top : cs.padding.top, v); return true;
			case prop_id::padding_bottom: ctx.own_length(cs.padding.bottom, parent ? parent->padding.bottom : cs.padding.bottom, v); return true;
			case prop_id::border_left_width: ctx.own_length(cs.borders.left.width, parent ? parent->borders.left.width : cs.borders.left.width, v); return true;
			case prop_id::border_right_width: ctx.own_length(cs.borders.right.width, parent ? parent->borders.right.width : cs.borders.right.width, v); return true;
			case prop_id::border_top_width: ctx.own_length(cs.borders.top.width, parent ? parent->borders.top.width : cs.borders.top.width, v); return true;
			case prop_id::border_bottom_width: ctx.own_length(cs.borders.bottom.width, parent ? parent->borders.bottom.width : cs.borders.bottom.width, v); return true;
			case prop_id::border_left_style:
				if (inherit && parent) cs.borders.left.style = parent->borders.left.style;
				else if (!initial && !unset) cs.borders.left.style = style_eval_ctx::keyword_of(v, border_style_none);
				return true;
			case prop_id::border_right_style:
				if (inherit && parent) cs.borders.right.style = parent->borders.right.style;
				else if (!initial && !unset) cs.borders.right.style = style_eval_ctx::keyword_of(v, border_style_none);
				return true;
			case prop_id::border_top_style:
				if (inherit && parent) cs.borders.top.style = parent->borders.top.style;
				else if (!initial && !unset) cs.borders.top.style = style_eval_ctx::keyword_of(v, border_style_none);
				return true;
			case prop_id::border_bottom_style:
				if (inherit && parent) cs.borders.bottom.style = parent->borders.bottom.style;
				else if (!initial && !unset) cs.borders.bottom.style = style_eval_ctx::keyword_of(v, border_style_none);
				return true;
			case prop_id::border_left_color:
			case prop_id::border_right_color:
			case prop_id::border_top_color:
			case prop_id::border_bottom_color:
			{
				const int side = id == prop_id::border_left_color    ? 0
				                 : id == prop_id::border_right_color ? 1
				                 : id == prop_id::border_top_color   ? 2
				                                                     : 3;
				css_border* const sides[] = {&cs.borders.left, &cs.borders.right, &cs.borders.top, &cs.borders.bottom};
				if (inherit && parent)
				{
					const css_border* const parent_sides[] = {&parent->borders.left, &parent->borders.right,
					                                          &parent->borders.top, &parent->borders.bottom};
					sides[side]->color = parent_sides[side]->color;
					ctx.border_color_set[side] = true;
				}
				else if (kind == css_value::kind::color)
				{
					sides[side]->color = v.color;
					ctx.border_color_set[side] = true;
				}
				return true;
			}
			case prop_id::border_top_left_radius_x: ctx.own_length(cs.borders.radius.top_left_x, cs.borders.radius.top_left_x, v); return true;
			case prop_id::border_top_left_radius_y: ctx.own_length(cs.borders.radius.top_left_y, cs.borders.radius.top_left_y, v); return true;
			case prop_id::border_top_right_radius_x: ctx.own_length(cs.borders.radius.top_right_x, cs.borders.radius.top_right_x, v); return true;
			case prop_id::border_top_right_radius_y: ctx.own_length(cs.borders.radius.top_right_y, cs.borders.radius.top_right_y, v); return true;
			case prop_id::border_bottom_right_radius_x: ctx.own_length(cs.borders.radius.bottom_right_x, cs.borders.radius.bottom_right_x, v); return true;
			case prop_id::border_bottom_right_radius_y: ctx.own_length(cs.borders.radius.bottom_right_y, cs.borders.radius.bottom_right_y, v); return true;
			case prop_id::border_bottom_left_radius_x: ctx.own_length(cs.borders.radius.bottom_left_x, cs.borders.radius.bottom_left_x, v); return true;
			case prop_id::border_bottom_left_radius_y: ctx.own_length(cs.borders.radius.bottom_left_y, cs.borders.radius.bottom_left_y, v); return true;
			default: return false;
			}
		}

		void apply_visual_and_layout_property(const style_eval_ctx& ctx, const prop_id id, const css_value& v,
		                                      const std::string_view text)
		{
			auto& cs = ctx.cs;
			const auto* parent = ctx.parent;
			const auto kind = v.type;
			const bool initial = kind == css_value::kind::initial;
			const bool inherit = kind == css_value::kind::inherit;
			const bool unset = kind == css_value::kind::unset;

			switch (id)
			{
			case prop_id::background_color:
				if (inherit) cs.bg.m_color = parent ? parent->bg.m_color : cs.bg.m_color;
				else if (kind == css_value::kind::color) cs.bg.m_color = v.color;
				else if (kind == css_value::kind::keyword) cs.bg.m_color = cs.inherited.color;
				else if (kind == css_value::kind::text) cs.bg.m_color = web_color();
				break;
			case prop_id::background_image:
				if (inherit) cs.bg.m_image = parent ? parent->bg.m_image : std::string();
				else if (kind == css_value::kind::text) cs.bg.m_image = css::parse_css_url(std::string(text));
				break;
			case prop_id::background_image_baseurl:
				if (kind == css_value::kind::text) cs.bg.m_baseurl = std::string(text);
				break;
			case prop_id::background_position:
				if (inherit && parent)
				{
					cs.bg.m_position.x = parent->bg.m_position.x;
					cs.bg.m_position.y = parent->bg.m_position.y;
				}
				else if (kind == css_value::kind::text)
				{
					parse_background_position(std::string(text), cs.bg.m_position);
					ctx.doc.cvt_units(cs.bg.m_position.x, ctx.font_size);
					ctx.doc.cvt_units(cs.bg.m_position.y, ctx.font_size);
				}
				break;
			case prop_id::background_size:
				if (inherit && parent)
				{
					cs.bg.m_position.width = parent->bg.m_position.width;
					cs.bg.m_position.height = parent->bg.m_position.height;
				}
				else if (kind == css_value::kind::text)
				{
					parse_background_size(std::string(text), cs.bg.m_position);
					ctx.doc.cvt_units(cs.bg.m_position.width, ctx.font_size);
					ctx.doc.cvt_units(cs.bg.m_position.height, ctx.font_size);
				}
				break;
			case prop_id::background_repeat:
				if (inherit && parent) cs.bg.m_repeat = parent->bg.m_repeat;
				else if (!initial && !unset) cs.bg.m_repeat = style_eval_ctx::keyword_of(v, background_repeat_repeat);
				break;
			case prop_id::background_attachment:
				if (inherit && parent) cs.bg.m_attachment = parent->bg.m_attachment;
				else if (!initial && !unset) cs.bg.m_attachment = style_eval_ctx::keyword_of(v, background_attachment_scroll);
				break;
			case prop_id::background_clip:
				if (inherit && parent) cs.bg.m_clip = parent->bg.m_clip;
				else if (!initial && !unset) cs.bg.m_clip = style_eval_ctx::keyword_of(v, background_box_border);
				break;
			case prop_id::background_origin:
				if (inherit && parent) cs.bg.m_origin = parent->bg.m_origin;
				else if (!initial && !unset) cs.bg.m_origin = style_eval_ctx::keyword_of(v, background_box_padding);
				break;
			case prop_id::potato_mask: ctx.masked = kind == css_value::kind::number && v.number == 1; break;
			case prop_id::flex_direction: ctx.own(&computed_style::flex_direction, v, style_eval_ctx::keyword_of(v, flex_direction_row)); break;
			case prop_id::flex_wrap: ctx.own(&computed_style::flex_wrap, v, style_eval_ctx::keyword_of(v, flex_wrap_nowrap)); break;
			case prop_id::justify_content: ctx.own(&computed_style::justify_content, v, style_eval_ctx::keyword_of(v, flex_justify_content_flex_start)); break;
			case prop_id::align_items: ctx.own(&computed_style::align_items, v, style_eval_ctx::keyword_of(v, flex_align_items_stretch)); break;
			case prop_id::align_self: ctx.own(&computed_style::align_self, v, style_eval_ctx::keyword_of(v, flex_align_items_stretch)); break;
			case prop_id::flex_grow: ctx.own(&computed_style::flex_grow, v, kind == css_value::kind::number ? v.number : 0.0f); break;
			case prop_id::flex_shrink: ctx.own(&computed_style::flex_shrink, v, kind == css_value::kind::number ? v.number : 1.0f); break;
			case prop_id::flex_basis: ctx.own_length(cs.flex_basis, parent ? parent->flex_basis : cs.flex_basis, v); break;
			case prop_id::gap:
				if (inherit && parent) cs.flex_gap = parent->flex_gap;
				else if (kind == css_value::kind::length) cs.flex_gap = static_cast<int>(ctx.resolve(v.length).val());
				break;
			case prop_id::row_gap: ctx.own_length(cs.row_gap, parent ? parent->row_gap : cs.row_gap, v); break;
			case prop_id::column_gap: ctx.own_length(cs.column_gap, parent ? parent->column_gap : cs.column_gap, v); break;
			case prop_id::grid_template_columns: ctx.own(&computed_style::grid_template_columns, v, std::string(text)); break;
			case prop_id::grid_template_rows: ctx.own(&computed_style::grid_template_rows, v, std::string(text)); break;
			case prop_id::grid_template_areas: ctx.own(&computed_style::grid_template_areas, v, std::string(text)); break;
			case prop_id::grid_auto_columns: ctx.own(&computed_style::grid_auto_columns, v, std::string(text)); break;
			case prop_id::grid_auto_rows: ctx.own(&computed_style::grid_auto_rows, v, std::string(text)); break;
			case prop_id::grid_row_start: ctx.own(&computed_style::grid_row_start, v, std::string(text)); break;
			case prop_id::grid_row_end: ctx.own(&computed_style::grid_row_end, v, std::string(text)); break;
			case prop_id::grid_column_start: ctx.own(&computed_style::grid_column_start, v, std::string(text)); break;
			case prop_id::grid_column_end: ctx.own(&computed_style::grid_column_end, v, std::string(text)); break;
			case prop_id::content: ctx.own(&computed_style::content, v, std::string(text)); break;
			default: break;
			}
		}
	}

	void element::compute_style()
	{
		const auto& parent_style = m_parent ? m_parent->m_css : computed_style::shared_initial();
		const computed_style* parent = m_parent ? parent_style.get() : nullptr;

		// The style attribute, the presentational hints and custom properties are this element's own; anything else
		// decided by the same declarations under a parent of the same style comes to the same style.
		const bool shareable = !m_inline_style && !m_hints && !m_declared.has_custom();
		document::style_key key;
		if (shareable)
		{
			key = {parent_style, static_cast<int>(m_type), m_declared.values()};
			if (const auto found = m_doc.m_style_cache.find(key); found != m_doc.m_style_cache.end())
			{
				m_css = found->second;
				++m_doc.m_style_counts.shared;
				return;
			}
		}
		++m_doc.m_style_counts.computed;

		auto computed = std::make_shared<computed_style>(computed_style::initial());
		auto& cs = *computed;
		auto& inherited = cs.inherited;
		if (parent)
		{
			inherited = parent->inherited;
			cs.custom_properties = parent->custom_properties;
		}
		else
		{
			inherited = inherited_style{};
			inherited.color = m_doc.get_def_color();
		}
		if (m_declared.has_custom())
		{
			auto merged = std::make_shared<std::unordered_map<std::string, std::string>>();
			if (cs.custom_properties) *merged = *cs.custom_properties;
			for (const auto& [name, value] : m_declared.custom_properties()) (*merged)[name] = value;
			cs.custom_properties = std::move(merged);
		}
		const auto custom_property = [&](const std::string& name)
		{
			if (!cs.custom_properties) return std::string();
			std::string lowered(name);
			for (auto& c : lowered) c = static_cast<char>(ascii_lower(static_cast<unsigned char>(c)));
			const auto found = cs.custom_properties->find(lowered);
			return found == cs.custom_properties->end() ? std::string() : found->second;
		};

		css_value substituted;
		std::string substituted_text;
		const auto value_of = [&](const declaration& d) -> std::pair<const css_value*, std::string_view>
		{
			if (d.parsed.type != css_value::kind::variable) return {&d.parsed, d.value};
			substituted_text = substitute_var_references(d.value, custom_property);
			trim(substituted_text);
			if (substituted_text.empty())
			{
				substituted = css_value();
				substituted.type = css_value::kind::unset;
			}
			else
			{
				substituted = parse_css_value(d.id, substituted_text);
			}
			return {&substituted, substituted_text};
		};

		// The font size first: every other length in em is this element's.
		const int default_size = m_doc.get_default_font_size();
		const int parent_size = parent && parent->font_size ? parent->font_size : default_size;
		{
			const auto* declared = m_declared.find(prop_id::font_size);
			cs.font_size = declared ? font_size_of(value_of(*declared).first, parent_size, default_size, m_doc)
			                        : parent_size;
		}

		bool border_color_set[4] = {};
		bool display_declared = false;
		bool masked = false;
		const style_eval_ctx ctx{m_doc, m_declared, cs, parent, cs.font_size, border_color_set, display_declared, masked};

		for (const auto* d : m_declared.values())
		{
			if (d->id == prop_id::font_size) continue;
			const auto [v, text] = value_of(*d);
			if (!apply_inherited_property(ctx, d->id, *v, text) && !apply_box_property(ctx, d->id, *v))
				apply_visual_and_layout_property(ctx, d->id, *v, text);
		}

		// An unset border colour, or currentColor, is the element's colour; a border styled none or hidden has no
		// width, for whatever reads its width.
		css_border* const sides[] = {&cs.borders.left, &cs.borders.right, &cs.borders.top, &cs.borders.bottom};
		for (int side = 0; side < 4; ++side)
		{
			if (!border_color_set[side]) sides[side]->color = inherited.color;
			if (sides[side]->style == border_style_none || sides[side]->style == border_style_hidden)
				sides[side]->width.set_value(0, css_units_px);
		}

		// A masked background shows only through its mask, which is not drawn: paint none rather than a block.
		if (masked)
		{
			cs.bg.m_color = web_color(0, 0, 0, 0);
			cs.bg.m_image.clear();
		}

		// The element of an <img> and the like is replaced content laid out as an inline block until a rule says.
		if (!display_declared && m_type == el_image) cs.display = display_inline_block;

		// Grid and flex items are blockified (CSS Display 3), so an inline value on a child of one becomes block
		// rather than collapsing to zero width. The parent box is the nearest ancestor that generates one.
		const computed_style* parent_box = parent;
		for (auto* el = m_parent; el && parent_box && parent_box->display == display_contents; el = el->m_parent)
		{
			parent_box = el->m_parent ? el->m_parent->m_css.get() : nullptr;
		}
		if (parent_box && (parent_box->grid_container || parent_box->display == display_flex ||
		                   parent_box->display == display_inline_flex))
		{
			if (cs.display == display_inline || cs.display == display_inline_block) cs.display = display_block;
		}
		// Floats and absolutely positioned boxes are blockified: a table stays a table and an inline flex container
		// becomes a block-level one. What generates no box has nothing to blockify.
		if (cs.display != display_none && cs.display != display_contents &&
		    (cs.position == element_position_absolute || cs.position == element_position_fixed ||
		     cs.float_side != float_none))
		{
			switch (cs.display)
			{
			case display_inline_flex: cs.display = display_flex; break;
			case display_table:
			case display_list_item:
			case display_block:
			case display_flex: break;
			default: cs.display = display_block; break;
			}
		}

		init_font(cs, parent);

		switch (inherited.line_height)
		{
		case line_height_kind::normal:
			cs.line_height = cs.font_metrics.height;
			cs.line_height_normal = true;
			break;
		case line_height_kind::number:
			cs.line_height = static_cast<int>(inherited.line_height_value * static_cast<float>(cs.font_size));
			cs.line_height_normal = false;
			break;
		case line_height_kind::pixels:
			cs.line_height = static_cast<int>(inherited.line_height_value);
			cs.line_height_normal = false;
			break;
		}

		if (cs.display == display_table)
		{
			if (inherited.border_collapse == border_collapse_separate)
			{
				auto x = inherited.border_spacing_x;
				auto y = inherited.border_spacing_y;
				cs.border_spacing_x = m_doc.cvt_units(x, cs.font_size);
				cs.border_spacing_y = m_doc.cvt_units(y, cs.font_size);
			}
			else
			{
				// Collapsed borders: a table has no padding, its cells' borders meet its own.
				for (auto* edge : {&cs.padding.left, &cs.padding.right, &cs.padding.top, &cs.padding.bottom})
					edge->set_value(0, css_units_px);
			}
		}

		if (shareable) m_doc.m_style_cache.emplace(std::move(key), computed);
		m_css = std::move(computed);
	}

	// The host's font for the computed font properties. An element whose font properties are its parent's takes
	// the parent's handle and metrics, without building the key to look it up.
	void element::init_font(computed_style& cs, const computed_style* parent)
	{
		const auto& font = cs.inherited;
		if (parent && parent->font && parent->font_size == cs.font_size)
		{
			const auto& from = parent->inherited;
			if (from.font_weight == font.font_weight && from.font_family == font.font_family &&
			    from.font_style == font.font_style && from.text_decoration == font.text_decoration)
			{
				cs.font = parent->font;
				cs.font_metrics = parent->font_metrics;
				return;
			}
		}
		cs.font = m_doc.get_font(font.font_family.empty() ? "inherit" : font.font_family, cs.font_size,
		                         std::to_string(font.font_weight), font.font_style, font.text_decoration,
		                         &cs.font_metrics);
	}
}
