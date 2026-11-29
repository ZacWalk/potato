// computed_style.h - The computed value of every property the engine reads, for one element. The cascade resolves
// them once per restyle from the declarations that won (computed_style.cpp); layout and paint only read them.
// Elements styled by the same rules under the same parent share one, immutable.

#pragma once
#include "style.h"

namespace webvis
{
	// How a line-height was given, which decides what a child inherits: a number scales each element's own font,
	// a length is inherited as the pixels it came to.
	enum class line_height_kind
	{
		normal,
		number,
		pixels,
	};

	// The inherited properties: a child starts from its parent's and changes only those it declares.
	struct inherited_style
	{
		web_color color{0, 0, 0};
		// The font-family list as declared, the document's default font when empty.
		std::string font_family;
		int font_weight = 400;
		std::string font_style = "normal";
		// Not inherited in CSS, but drawn through the text of every descendant, which this approximates.
		std::string text_decoration = "none";
		line_height_kind line_height = line_height_kind::normal;
		float line_height_value = 0;
		// The types are qualified: a member named as its type would otherwise change what the name means here.
		webvis::text_align text_align = text_align_left;
		webvis::white_space white_space = white_space_normal;
		webvis::visibility visibility = visibility_visible;
		webvis::text_transform text_transform = text_transform_none;
		webvis::list_style_type list_style_type = list_style_type_disc;
		webvis::list_style_position list_style_position = list_style_position_outside;
		std::string list_style_image;
		std::string list_style_image_baseurl;
		std::string cursor = "auto";
		css_length text_indent;
		webvis::border_collapse border_collapse = border_collapse_separate;
		webvis::caption_side caption_side = caption_side_top;
		css_length border_spacing_x;
		css_length border_spacing_y;
	};

	struct computed_style
	{
		inherited_style inherited;

		// The custom properties, inherited like the others: the parent's, with this element's own on top. Shared
		// until an element declares one. var() in this element's declarations resolves against them.
		std::shared_ptr<const std::unordered_map<std::string, std::string>> custom_properties;

		// The font: its size in pixels, the host's face for the family list, weight, style and decoration, and the
		// face's metrics.
		int font_size = 16;
		font_handle font = 0;
		webvis::font_metrics font_metrics;
		// The line height in pixels; `normal` is the font's own height.
		int line_height = 0;
		bool line_height_normal = true;

		webvis::style_display display = display_inline;
		// Grid and flow-root containers are laid out as blocks that are also these.
		bool grid_container = false;
		bool flow_root = false;
		element_position position = element_position_static;
		element_float float_side = float_none;
		element_clear clear = clear_none;
		webvis::overflow overflow = overflow_visible;
		webvis::box_sizing box_sizing = box_sizing_content_box;
		webvis::vertical_align vertical_align = va_baseline;
		int z_index = 0;

		// Lengths are pixels or percentages: font and viewport units, and calc()'s terms in them, are resolved. An
		// auto or none is a predefined length, as css_length keeps keywords.
		css_length width;
		css_length height;
		css_length min_width;
		css_length min_height;
		css_length max_width;
		css_length max_height;
		css_offsets offsets;
		css_margins margins;
		css_margins padding;
		// A border styled none or hidden is no width.
		css_borders borders;
		webvis::background bg;

		webvis::flex_direction flex_direction = flex_direction_row;
		webvis::flex_wrap flex_wrap = flex_wrap_nowrap;
		flex_justify_content justify_content = flex_justify_content_flex_start;
		flex_align_items align_items = flex_align_items_stretch;
		// auto, the container's alignment, is stretch.
		flex_align_items align_self = flex_align_items_stretch;
		float flex_grow = 0;
		float flex_shrink = 1;
		css_length flex_basis;
		// `gap` between flex items, in pixels.
		int flex_gap = 0;

		// A grid's gaps, as lengths, normal being none; and its templates and the placements of its items as
		// declared, which layout_grid.cpp reads.
		css_length row_gap;
		css_length column_gap;
		std::string grid_template_columns;
		std::string grid_template_rows;
		std::string grid_template_areas;
		std::string grid_auto_columns;
		std::string grid_auto_rows;
		std::string grid_row_start;
		std::string grid_row_end;
		std::string grid_column_start;
		std::string grid_column_end;

		// A table's border spacing, in pixels.
		int border_spacing_x = 0;
		int border_spacing_y = 0;

		// What a ::before or ::after shows, as declared; empty for none.
		std::string content;

		// The style of an element no rule styles: every property's initial value.
		static const computed_style& initial();
		// The same, shared, for what has no style of its own: text nodes, and elements not styled yet.
		static const std::shared_ptr<const computed_style>& shared_initial();
	};

	class document;

	// What a box needs when its element's style changes: nothing, a repaint, a relayout, or the box tree built
	// again, for what decides which boxes there are and what they hold.
	enum class style_change
	{
		none,
		paint,
		layout,
		boxes,
	};

	// The change from `before` to `after`. `fonts` says whether the text in it has to be measured again, which
	// asks for a relayout only if some text comes out another size.
	style_change compare_styles(const computed_style& before, const computed_style& after, bool& fonts);

	// The style of a box no element generates - a run of text, or an anonymous box the box tree adds - inside an
	// element styled `parent`: the parent's inherited properties and font, the initial values of the rest, and the
	// display given. Every such box under parents styled alike shares one, for as long as the document keeps it.
	std::shared_ptr<const computed_style> anonymous_style(document& doc,
	                                                      const std::shared_ptr<const computed_style>& parent,
	                                                      style_display display);

	// A table with a caption is two boxes (CSS 2.1 17.4): a block-level wrapper, holding the captions and the
	// table, takes what places the table - its margins, float, clear, position, offsets and z-index - and the
	// table box keeps the rest.
	std::shared_ptr<const computed_style> table_wrapper_style(document& doc,
	                                                          const std::shared_ptr<const computed_style>& table);
	std::shared_ptr<const computed_style> table_box_style(document& doc,
	                                                      const std::shared_ptr<const computed_style>& table);
}
