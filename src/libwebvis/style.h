// style.h - CSS engine: border/background structs, the renderer that paints
// through a webvis::device_context, the style property map, media query
// evaluation, CSS selectors with specificity, and the css stylesheet container.

#pragma once
#include "core.h"

#include <array>
#include <optional>

namespace webvis
{

	struct css_border
	{
		css_length width;
		border_style style = border_style_none;
		web_color color;

		css_border() = default;
		css_border(const css_border&) = default;
		css_border& operator=(const css_border&) = default;
	};

	struct css_border_radius
	{
		css_length top_left_x;
		css_length top_left_y;
		css_length top_right_x;
		css_length top_right_y;
		css_length bottom_right_x;
		css_length bottom_right_y;
		css_length bottom_left_x;
		css_length bottom_left_y;

		css_border_radius() = default;
		css_border_radius(const css_border_radius&) = default;
		css_border_radius& operator=(const css_border_radius&) = default;
	};

	struct css_borders
	{
		css_border left;
		css_border top;
		css_border right;
		css_border bottom;
		css_border_radius radius;

		css_borders() = default;
		css_borders(const css_borders&) = default;
		css_borders& operator=(const css_borders&) = default;
	};

	class background
	{
	public:
		std::string m_image;
		std::string m_baseurl;
		web_color m_color{0, 0, 0, 0};
		background_attachment m_attachment = background_attachment_scroll;
		css_position m_position;
		background_repeat m_repeat = background_repeat_repeat;
		background_box m_clip = background_box_border;
		background_box m_origin = background_box_padding;
		css_border_radius m_radius;

		background() = default;
		background(const background&) = default;
		~background() = default;
		background& operator=(const background&) = default;
	};

	class background_paint
	{
	public:
		image_ptr image;
		background_attachment attachment = background_attachment_scroll;
		background_repeat repeat = background_repeat_repeat;
		web_color color{0, 0, 0, 0};
		position clip_box;
		position origin_box;
		position border_box;
		css_border_radius border_radius;
		size image_size;
		int position_x = 0;
		int position_y = 0;
		bool is_root = false;

		background_paint() = default;
		background_paint(const background_paint&) = default;
	};

	struct list_marker
	{
		std::string image;
		std::string baseurl;
		list_style_type marker_type;
		web_color color;
		position pos;
		// A counter style's marker: the item's number as that style writes it, drawn in `font` at pos.
		std::string text;
		font_handle font = 0;
	};

	// Measuring an image needs no drawing surface, so layout can call this without
	// a renderer or a window.
	size image_size(const image_ptr& img);

	// Paints a laid-out document through a stateless device_context. The renderer
	// itself holds only the clip stack and the origin of the client area; every
	// drawing call it makes is fully specified.
	class renderer
	{
	protected:
		position::vector m_clips;
		device_context* _ctx;
		position _client_pos;
		int _clip_depth = 0;

	public:
		renderer(device_context& ctx, const position& client_pos) : _ctx(&ctx), _client_pos(client_pos) {}

		~renderer() = default;

		void draw_image(const image_ptr& img, const position& pos);

		void apply_clip();
		void del_clip();

		void draw_background(renderer& r, const background_paint& bg);
		void draw_borders(const css_borders& borders, const position& draw_pos, bool root);
		void draw_ellipse(int x, int y, int width, int height, const web_color& color, int line_width);
		void draw_list_marker(const list_marker& marker);
		void draw_text(std::string_view text, font_handle hFont, const web_color& color, const position& pos);
		void fill_ellipse(int x, int y, int width, int height, const web_color& color);
		void fill_rect(const position& pos, const web_color& color, const css_border_radius& radius);
		void fill_rect(int x, int y, int width, int height, const web_color& color, const css_border_radius& radius);
		void release_clip();
		void set_clip(const position& pos, bool valid_x, bool valid_y);
	};

	class property_value
	{
	public:
		std::string m_value;
		bool m_important = false;

		property_value() = default;

		property_value(std::string val, const bool imp) : m_value(std::move(val)), m_important(imp) {}

		property_value(const property_value&) = default;
		property_value(property_value&&) = default;
		property_value& operator=(const property_value&) = default;
		property_value& operator=(property_value&&) = default;
	};

	// Every property this engine can actually read. Author CSS naming anything else
	// is discarded at parse time -- nothing would ever look it up, and real pages
	// carry a lot of it (transitions, transforms, grid, box-shadow ...).
	enum class prop_id : uint16_t
	{
		potato_border_spacing_x,
		potato_border_spacing_y,
		// Set where mask-image names a mask, which is not drawn; see style::add_property.
		potato_mask,
		align_items,
		align_self,
		background_attachment,
		background_clip,
		background_color,
		background_image,
		background_image_baseurl,
		background_origin,
		background_position,
		background_repeat,
		background_size,
		border_bottom_color,
		border_bottom_left_radius_x,
		border_bottom_left_radius_y,
		border_bottom_right_radius_x,
		border_bottom_right_radius_y,
		border_bottom_style,
		border_bottom_width,
		border_collapse,
		border_left_color,
		border_left_style,
		border_left_width,
		border_radius_x,
		border_radius_y,
		border_right_color,
		border_right_style,
		border_right_width,
		border_spacing,
		border_top_color,
		border_top_left_radius_x,
		border_top_left_radius_y,
		border_top_right_radius_x,
		border_top_right_radius_y,
		border_top_style,
		border_top_width,
		border_width,
		bottom,
		box_sizing,
		caption_side,
		clear,
		color,
		column_gap,
		content,
		cursor,
		display,
		flex_basis,
		flex_direction,
		flex_grow,
		flex_shrink,
		flex_wrap,
		float_,
		font_family,
		font_size,
		font_style,
		font_variant,
		font_weight,
		gap,
		grid_auto_columns,
		grid_auto_flow,
		grid_auto_rows,
		grid_column_end,
		grid_column_start,
		grid_row_end,
		grid_row_start,
		grid_template_areas,
		grid_template_columns,
		grid_template_rows,
		height,
		justify_content,
		justify_self,
		left,
		line_height,
		list_style_image,
		list_style_image_baseurl,
		list_style_position,
		list_style_type,
		margin_bottom,
		margin_left,
		margin_right,
		margin_top,
		max_height,
		max_width,
		min_height,
		min_width,
		overflow,
		padding_bottom,
		padding_left,
		padding_right,
		padding_top,
		position,
		right,
		row_gap,
		text_align,
		text_decoration,
		text_indent,
		text_transform,
		top,
		vertical_align,
		visibility,
		white_space,
		width,
		z_index,

		count,
		unknown = 0xFFFF,
	};

	// Semicolon table in prop_id order; searched by value_index.
	extern const char* prop_id_strings;

	prop_id prop_from_name(std::string_view name);

	// A declared value, parsed once, as its stylesheet is. Which fields mean anything depends on the property;
	// parse_css_value says. A value that uses var() can be read only for an element, once its variables are
	// substituted, so it waits as text until then.
	struct css_value
	{
		enum class kind : uint8_t
		{
			// Read from the declaration's text when an element is styled: url(), font-family, content, the grid
			// templates and placements, background-position and -size, cursor, text-decoration.
			text,
			// `keyword` indexes the property's keyword table, or is -1 for a word the table does not have.
			keyword,
			// `length`, which may be one of the property's keywords, as css_length keeps them.
			length,
			color,
			number,
			inherit,
			initial,
			// unset, revert and revert-layer: the inherited value of an inherited property, else the initial one.
			unset,
			// Uses var(): parsed when an element is styled.
			variable,
		};

		kind type = kind::text;
		int keyword = -1;
		float number = 0;
		web_color color;
		css_length length;
	};

	// The value `text` declares for a property, read as that property reads it.
	css_value parse_css_value(prop_id id, std::string_view text);

	// `value` with every var() replaced by what `resolve` says the custom property it names holds, or by its
	// fallback; references inside what replaces them are followed too, a cycle ending at the fallback.
	std::string substitute_var_references(std::string_view value,
	                                      const std::function<std::string(const std::string&)>& resolve);

	// display keywords beyond style_display: laid out as blocks or inline blocks that are also these.
	constexpr int css_display_grid = 100;
	constexpr int css_display_inline_grid = 101;
	constexpr int css_display_flow_root = 102;
	constexpr int css_display_contents = 103;

	// One property set by one rule, the style attribute or a presentational hint.
	struct declaration
	{
		prop_id id;
		bool important;
		std::string value;
		css_value parsed;
	};

	class style
	{
		// Sorted by id, so a cascade merge is a linear walk over integers rather
		// than a tree of case-insensitive string compares.
		std::vector<declaration> m_props;

		// Author-defined --custom properties. Their names are case-sensitive, so a hash lookup is exact.
		std::unordered_map<std::string, std::string> m_custom;

		declaration* find(prop_id id);
		const declaration* find(prop_id id) const;

	public:
		style() = default;
		style(const style&) = default;
		style(style&&) noexcept = default;
		style& operator=(const style&) = default;
		style& operator=(style&&) noexcept = default;

		void add(const std::string& txt, const std::string& baseurl) { parse(txt, baseurl); }

		void add_property(const std::string& name, const std::string& val, const std::string& baseurl, bool important);

		std::string_view get_property(const prop_id id) const
		{
			const auto* e = find(id);
			return e ? std::string_view(e->value) : std::string_view();
		}

		const std::vector<declaration>& declarations() const { return m_props; }
		const std::unordered_map<std::string, std::string>& custom_properties() const { return m_custom; }

		std::string_view get_custom_property(std::string_view name) const;
		// The same, for a name already lowercased, as declaration names are.
		std::string_view find_custom(const std::string& lowered_name) const;
		bool has_custom() const { return !m_custom.empty(); }

		// A property this engine reads, either itself or through the shorthand that sets it.
		static bool is_known_property(const std::string& name);

		void combine(const style& src);

		void clear()
		{
			m_props.clear();
			m_custom.clear();
		}

	private:
		void parse_property(const std::string& txt, const std::string& baseurl);
		void parse_property(const std::string& name, const std::string& val, const std::string& baseurl);
		void parse(const std::string& txt, const std::string& baseurl);
		void parse_short_border(const std::string& key, const std::string& val, bool important);
		void parse_border_style(const char* style, const std::string& val, bool important);
		void parse_short_background(const std::string& val, const std::string& baseurl, bool important);
		void parse_short_font(const std::string& val, bool important);
		void parse_grid_template(const std::string& val, bool important);

		void add_parsed_property(const std::string& name, const std::string& val, bool important);
		void add_parsed_property(prop_id id, std::string_view val, bool important);
		void remove_property(const std::string& name, bool important);
	};

	// What the cascade decided for one element: for each property, the declaration that won, pointed at in the
	// rule, style attribute or presentational hints that hold it, all of which outlive the decision; and the
	// custom properties, copied.
	class declared_values
	{
		std::vector<const declaration*> m_values; // sorted by property
		std::unordered_map<std::string, std::string> m_custom;

	public:
		void clear()
		{
			m_values.clear();
			m_custom.clear();
		}

		// Merges `rules` in, in cascade order: each of its declarations replaces the property's value so far unless
		// that one is important and it is not.
		void add(const style& rules);

		const declaration* find(prop_id id) const;
		std::string_view get(const prop_id id) const
		{
			const auto* found = find(id);
			return found ? std::string_view(found->value) : std::string_view();
		}
		const std::vector<const declaration*>& values() const { return m_values; }

		bool has_custom() const { return !m_custom.empty(); }
		std::string_view find_custom(const std::string& lowered_name) const;
		const std::unordered_map<std::string, std::string>& custom_properties() const { return m_custom; }
	};

	// How a media feature compares with the value a query names.
	enum class media_comparison
	{
		boolean, // "(hover)": true unless the feature is none, no-preference or zero
		equal,
		at_least,
		at_most,
		greater,
		less,
	};

	// One feature test of a media query: "(min-width: 640px)", "(width >= 640px)", "(hover: hover)" or "(color)".
	struct media_query_expression
	{
		media_feature feature = media_feature_width;
		media_comparison comparison = media_comparison::boolean;
		// A length in pixels, a resolution in dots per inch, a ratio as width over height, or an integer.
		float number = 0;
		// The value of a discrete feature, such as orientation or prefers-color-scheme.
		std::string keyword;

		bool check(const media_features& features) const;
	};

	// A test, or several joined by and, or or not, as "(min-width: 640px) and (hover: hover)".
	struct media_condition
	{
		enum class kind
		{
			test,
			all_of,
			any_of,
			negation,
		};

		kind type = kind::test;
		media_query_expression test;
		std::vector<media_condition> terms;

		bool check(const media_features& features) const;
	};

	// "[not|only] type [and condition]" or a bare condition. A query naming a feature or a media type this engine
	// does not know never matches, as in a browser.
	class media_query
	{
		std::optional<media_condition> m_condition;
		media_type m_media_type = media_type_all;
		bool m_not = false;
		bool m_valid = true;

	public:
		media_query() = default;
		media_query(const media_query&) = default;

		static std::shared_ptr<media_query> create_from_string(const std::string& str);
		bool check(const media_features& features) const;
	};

	class media_query_list
	{
		std::vector<std::shared_ptr<media_query>> m_queries;
		// The list of an enclosing @media rule, which has to match as well.
		std::shared_ptr<media_query_list> m_outer;
		bool m_is_used = false;

	public:
		media_query_list() = default;
		media_query_list(const media_query_list&) = default;

		// Null for an empty list, which restricts nothing - unless it is nested in an outer list, which is returned.
		static std::shared_ptr<media_query_list> create_from_string(
			const std::string& str, const std::shared_ptr<media_query_list>& outer = {});
		bool is_used() const { return m_is_used; }
		bool check(const media_features& features) const;

		bool apply_media_features(const media_features& features); // returns true if the m_is_used changed
	};

	class document;

	//////////////////////////////////////////////////////////////////////////

	enum attr_select_condition
	{
		select_exists,
		select_equal,
		select_contain_str,
		select_contain_word, // [a~=v]: v is one of the attribute's whitespace-separated words
		select_dash_match,   // [a|=v]: the attribute is v, or starts with v-
		select_start_str,
		select_end_str,
		select_pseudo_class,
		select_pseudo_element,
	};

	//////////////////////////////////////////////////////////////////////////

	class css_element_selector;

	struct css_attribute_selector
	{
		std::string attribute;
		std::string val;
		attr_select_condition condition = select_exists;

		// A pseudo-class is read once, as the selector is parsed: its index in pseudo_class_strings, or -1 for one
		// matched by name against the element's state (hover, active, link); the An+B of the nth- family; the
		// compound selector :not() negates; and the compound selectors :is() and :where() match any of. A list
		// that holds a complex selector, which only a compound one can stand for here, matches nothing.
		int pseudo = -1;
		int nth_a = 0;
		int nth_b = 0;
		std::shared_ptr<css_element_selector> negated;
		std::vector<std::shared_ptr<css_element_selector>> any_of;
	};

	//////////////////////////////////////////////////////////////////////////

	class css_element_selector
	{
	public:
		std::string m_tag;
		std::vector<css_attribute_selector> m_attrs;

		void parse(const std::string& txt);

		// "odd", "even", "3", "2n+1", "-n+3": the a and b of An+B.
		static void parse_nth(const std::string& param, int& a, int& b);
	};

	//////////////////////////////////////////////////////////////////////////

	enum css_combinator
	{
		combinator_descendant,
		combinator_child,
		combinator_adjacent_sibling,
		combinator_general_sibling
	};

	//////////////////////////////////////////////////////////////////////////

	// Bucket key used to index a css_selector by its rightmost compound selector.
	// Computed once at parse time so apply_stylesheet only probes selectors whose
	// rightmost could possibly match the current element.
	struct selector_key
	{
		enum kind_t
		{
			bucket_id,
			bucket_class,
			bucket_tag,
			bucket_universal
		};

		kind_t kind = bucket_universal;
		// For bucket_class, this is a space-separated list of ALL classes the selector
		// requires; the selector is registered under each. For bucket_id/bucket_tag,
		// it's the single id/tag name. Unused for bucket_universal.
		std::vector<std::string> values;
	};

	//////////////////////////////////////////////////////////////////////////

	// The tags, ids and classes of the ancestors of the element being matched, kept as the cascade walks down the
	// tree, so a selector that needs an ancestor none of them is can be rejected without walking up to look - the
	// most a descendant combinator costs. A counting Bloom filter: it can say "maybe" wrongly, never "no".
	class ancestor_filter
	{
		std::array<uint8_t, 4096> m_counts{};

	public:
		// The hash of a feature: kind is 't' for a tag, '#' for an id, '.' for a class; the name is lowercase.
		static uint32_t hash(const char kind, const std::string_view name)
		{
			uint32_t h = 2166136261u ^ static_cast<uint8_t>(kind);
			for (const auto c : name) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
			return h;
		}

		void add(const uint32_t h)
		{
			for (const auto slot : {h & 4095u, (h >> 12) & 4095u})
				if (m_counts[slot] < 255) ++m_counts[slot];
		}

		void remove(const uint32_t h)
		{
			// A saturated count stays, so the filter never forgets a feature still present.
			for (const auto slot : {h & 4095u, (h >> 12) & 4095u})
				if (m_counts[slot] > 0 && m_counts[slot] < 255) --m_counts[slot];
		}

		bool may_contain(const uint32_t h) const { return m_counts[h & 4095u] && m_counts[(h >> 12) & 4095u]; }
	};

	//////////////////////////////////////////////////////////////////////////

	class css_selector
	{
	public:
		int m_specificity = 0;
		css_element_selector m_right;
		std::shared_ptr<css_selector> m_left;
		css_combinator m_combinator = combinator_descendant;
		std::shared_ptr<style> m_style;
		int m_order = 0;
		// The stylesheet's place in document order (document::next_sheet); 0 for the user-agent sheet.
		int m_sheet = 0;
		// Place in cascade order among all the selectors, so candidates from several buckets sort as integers.
		int m_rank = 0;
		// The tags, ids and classes some ancestor of a matching element must carry (ancestor_filter::hash); a
		// selector needing one no ancestor has is passed over without being matched.
		std::vector<uint32_t> m_ancestor_hashes;
		std::shared_ptr<media_query_list> m_media_query;
		selector_key m_key;

		// From the built-in user-agent stylesheet. The cascade weighs origin before
		// specificity, so such a rule loses to every author rule.
		bool m_user_agent = false;

		css_selector(const std::shared_ptr<style>& s, const std::shared_ptr<media_query_list>& media) :
			m_style(s), m_media_query(media)
		{
		}

		~css_selector() {}

		bool parse(const std::string& text);
		void calc_specificity();

		bool is_media_valid() const
		{
			if (!m_media_query)
			{
				return true;
			}

			return m_media_query->is_used();
		}

		void add_media_to_doc(const std::shared_ptr<document>& doc) const;
	};

	//////////////////////////////////////////////////////////////////////////

	// Cascade order, least significant last: origin (user agent below author),
	// then specificity, then the stylesheet's place in the document, then source order.
	inline bool operator>(const css_selector& v1, const css_selector& v2)
	{
		if (v1.m_user_agent != v2.m_user_agent)
		{
			return v2.m_user_agent;
		}
		if (v1.m_specificity != v2.m_specificity)
		{
			return v1.m_specificity > v2.m_specificity;
		}
		if (v1.m_sheet != v2.m_sheet)
		{
			return v1.m_sheet > v2.m_sheet;
		}
		return v1.m_order > v2.m_order;
	}

	inline bool operator<(const css_selector& v1, const css_selector& v2)
	{
		if (v1.m_user_agent != v2.m_user_agent)
		{
			return v1.m_user_agent;
		}
		if (v1.m_specificity != v2.m_specificity)
		{
			return v1.m_specificity < v2.m_specificity;
		}
		if (v1.m_sheet != v2.m_sheet)
		{
			return v1.m_sheet < v2.m_sheet;
		}
		return v1.m_order < v2.m_order;
	}

	inline bool operator>(const std::shared_ptr<css_selector>& v1, const std::shared_ptr<css_selector>& v2)
	{
		return *v1 > *v2;
	}

	inline bool operator<(const std::shared_ptr<css_selector>& v1, const std::shared_ptr<css_selector>& v2)
	{
		return *v1 < *v2;
	}

	//////////////////////////////////////////////////////////////////////////

	class used_selector
	{
	public:
		// Owned by the document's stylesheets, which outlive every element.
		const css_selector* m_selector;
		bool m_used = false;

		used_selector(const css_selector* s, const bool used) : m_selector(s), m_used(used) {}
	};

	class css
	{
		std::vector<std::shared_ptr<css_selector>> m_selectors;

		// Bucketed index: element selection probes only the buckets matching the
		// element's tag / id / class names plus a universal fallback. Rebuilt from
		// m_selectors each sort_selectors() call, each in cascade order.
		using selector_list = std::vector<const css_selector*>;
		std::unordered_map<std::string, selector_list> m_by_id;
		std::unordered_map<std::string, selector_list> m_by_class;
		std::unordered_map<std::string, selector_list> m_by_tag;
		selector_list m_universal;

	public:
		css() = default;
		~css() = default;

		const std::vector<std::shared_ptr<css_selector>>& selectors() const { return m_selectors; }

		// Bucketed accessors used by element::apply_stylesheet. Returns nullptr when
		// the bucket is empty; callers are expected to handle the empty case cheaply.
		const selector_list* selectors_by_id(const std::string& id) const
		{
			const auto it = m_by_id.find(id);
			return it == m_by_id.end() ? nullptr : &it->second;
		}

		const selector_list* selectors_by_class(const std::string& cls) const
		{
			const auto it = m_by_class.find(cls);
			return it == m_by_class.end() ? nullptr : &it->second;
		}

		const selector_list* selectors_by_tag(const std::string& tag) const
		{
			const auto it = m_by_tag.find(tag);
			return it == m_by_tag.end() ? nullptr : &it->second;
		}

		const selector_list& universal_selectors() const { return m_universal; }

		void clear()
		{
			m_selectors.clear();
			m_by_id.clear();
			m_by_class.clear();
			m_by_tag.clear();
			m_universal.clear();
		}

		void parse_stylesheet(const std::string& str, const std::string& baseurl, document& doc,
		                      std::shared_ptr<media_query_list>& media, int sheet = -1);

		// The built-in sheet: every rule it adds ranks below the author's.
		void parse_user_agent_stylesheet(const std::string& str, document& doc,
		                                 std::shared_ptr<media_query_list>& media);
		void sort_selectors();

		static std::string parse_css_url(const std::string& str);

		// Whether this engine meets the condition of an @supports rule.
		static bool supports(const std::string& condition);

	private:
		bool m_parsing_user_agent = false;
		// The sheet the rules being parsed belong to; see css_selector::m_sheet.
		int m_parsing_sheet = 0;

		void parse_atrule(const std::string& text, const std::string& baseurl, document& doc,
		                  std::shared_ptr<media_query_list>& media);
		void parse_selectors(const std::string& txt, const std::shared_ptr<style>& styles,
		                     std::shared_ptr<media_query_list>& media);

		void add_selector(const std::shared_ptr<css_selector>& selector)
		{
			selector->m_order = static_cast<int>(m_selectors.size());
			selector->m_user_agent = m_parsing_user_agent;
			selector->m_sheet = m_parsing_sheet;
			m_selectors.push_back(selector);
		}

		// Build m_by_id/m_by_class/m_by_tag/m_universal from m_selectors. Assumes
		// m_selectors is already sorted by (specificity, order).
		void rebuild_buckets();
	};

} // namespace webvis
