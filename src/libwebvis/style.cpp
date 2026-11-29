// style.cpp - CSS shorthand parsing, media query evaluation, selector matching,
// at-rule handling, stylesheet loading, and rendering of text, borders,
// backgrounds, and images through webvis::device_context.

#include "pch.h"
#include "document.h"

namespace webvis
{

	const char* prop_id_strings =
		"-potato-border-spacing-x;-potato-border-spacing-y;-potato-mask;align-items;align-self;"
		"background-attachment;background-clip;background-color;background-image;"
		"background-image-baseurl;background-origin;background-position;background-repeat;"
		"background-size;border-bottom-color;border-bottom-left-radius-x;border-bottom-left-radius-y;"
		"border-bottom-right-radius-x;border-bottom-right-radius-y;border-bottom-style;border-bottom-width;"
		"border-collapse;border-left-color;border-left-style;border-left-width;"
		"border-radius-x;border-radius-y;border-right-color;border-right-style;"
		"border-right-width;border-spacing;border-top-color;border-top-left-radius-x;"
		"border-top-left-radius-y;border-top-right-radius-x;border-top-right-radius-y;border-top-style;"
		"border-top-width;border-width;bottom;box-sizing;caption-side;"
		"clear;color;column-gap;content;cursor;"
		"display;flex-basis;flex-direction;flex-grow;"
		"flex-shrink;flex-wrap;float;font-family;"
		"font-size;font-style;font-variant;font-weight;"
		"gap;grid-auto-columns;grid-auto-flow;grid-auto-rows;"
		"grid-column-end;grid-column-start;grid-row-end;grid-row-start;"
		"grid-template-areas;grid-template-columns;grid-template-rows;"
		"height;justify-content;justify-self;left;"
		"line-height;list-style-image;list-style-image-baseurl;list-style-position;"
		"list-style-type;margin-bottom;margin-left;margin-right;"
		"margin-top;max-height;max-width;min-height;"
		"min-width;overflow;padding-bottom;padding-left;"
		"padding-right;padding-top;position;right;row-gap;"
		"text-align;text-decoration;text-indent;text-transform;"
		"top;vertical-align;visibility;white-space;"
		"width;z-index";

	prop_id prop_from_name(const std::string_view name)
	{
		const auto i = value_index(name, prop_id_strings);
		return i < 0 ? prop_id::unknown : static_cast<prop_id>(i);
	}

	bool style::is_known_property(const std::string& name)
	{
		// The shorthands add_property expands into the properties of prop_id_strings.
		static constexpr const char* shorthands =
			"background;border;border-left;border-right;border-top;border-bottom;border-color;border-style;"
			"border-radius;border-top-left-radius;border-top-right-radius;border-bottom-left-radius;"
			"border-bottom-right-radius;font;list-style;margin;padding;flex;flex-flow;grid-template;grid-area;"
			"grid-row;grid-column;grid-gap;grid-row-gap;grid-column-gap";
		return prop_from_name(name) != prop_id::unknown || value_in_list(name, shorthands);
	}

	declaration* style::find(const prop_id id)
	{
		const auto it = std::lower_bound(m_props.begin(), m_props.end(), id,
		                                 [](const declaration& e, const prop_id v) { return e.id < v; });
		return it != m_props.end() && it->id == id ? &*it : nullptr;
	}

	const declaration* style::find(const prop_id id) const
	{
		return const_cast<style*>(this)->find(id);
	}

	css_value parse_css_value(const prop_id id, const std::string_view declared)
	{
		using kind = css_value::kind;
		css_value value;
		const auto text = trimmed(std::string(declared));
		if (text.find("var(") != std::string::npos)
		{
			value.type = kind::variable;
			return value;
		}
		if (is_equal(text, "inherit"))
		{
			value.type = kind::inherit;
			return value;
		}
		if (is_equal(text, "initial"))
		{
			value.type = kind::initial;
			return value;
		}
		if (is_equal(text, "unset") || is_equal(text, "revert") || is_equal(text, "revert-layer"))
		{
			value.type = kind::unset;
			return value;
		}

		const auto keyword = [&](const char* table)
		{
			value.type = kind::keyword;
			value.keyword = value_index(text, table, -1);
		};
		const auto length = [&](const char* keywords)
		{
			value.type = kind::length;
			value.length.fromString(text, keywords);
		};
		const auto color = [&]
		{
			// currentColor is the keyword 0; a colour this engine cannot name is left as text.
			if (is_equal(text, "currentcolor"))
			{
				value.type = kind::keyword;
				value.keyword = 0;
			}
			else if (web_color::is_color(text))
			{
				value.type = kind::color;
				value.color = web_color::from_string(text);
			}
		};
		const auto number = [&]
		{
			value.type = kind::number;
			value.number = safe_stof(text);
		};

		switch (id)
		{
		case prop_id::potato_border_spacing_x:
		case prop_id::potato_border_spacing_y:
		case prop_id::min_height:
		case prop_id::padding_left:
		case prop_id::padding_right:
		case prop_id::padding_top:
		case prop_id::padding_bottom:
		case prop_id::border_top_left_radius_x:
		case prop_id::border_top_left_radius_y:
		case prop_id::border_top_right_radius_x:
		case prop_id::border_top_right_radius_y:
		case prop_id::border_bottom_right_radius_x:
		case prop_id::border_bottom_right_radius_y:
		case prop_id::border_bottom_left_radius_x:
		case prop_id::border_bottom_left_radius_y: length(""); break;
		case prop_id::width:
		case prop_id::height:
		case prop_id::left:
		case prop_id::right:
		case prop_id::top:
		case prop_id::bottom:
		case prop_id::margin_left:
		case prop_id::margin_right:
		case prop_id::margin_top:
		case prop_id::margin_bottom:
		case prop_id::min_width:
		case prop_id::flex_basis: length("auto"); break;
		case prop_id::max_width:
		case prop_id::max_height: length("none"); break;
		case prop_id::border_left_width:
		case prop_id::border_right_width:
		case prop_id::border_top_width:
		case prop_id::border_bottom_width: length(border_width_strings); break;
		case prop_id::gap:
		case prop_id::row_gap:
		case prop_id::column_gap: length("normal"); break;
		case prop_id::font_size: length(font_size_strings); break;
		case prop_id::line_height: length("normal"); break;
		case prop_id::text_indent: length("0"); break;
		case prop_id::color:
		case prop_id::background_color:
		case prop_id::border_left_color:
		case prop_id::border_right_color:
		case prop_id::border_top_color:
		case prop_id::border_bottom_color: color(); break;
		case prop_id::border_left_style:
		case prop_id::border_right_style:
		case prop_id::border_top_style:
		case prop_id::border_bottom_style: keyword(border_style_strings); break;
		case prop_id::border_collapse: keyword(border_collapse_strings); break;
		case prop_id::align_items:
		case prop_id::align_self: keyword(flex_align_items_strings); break;
		case prop_id::background_attachment: keyword(background_attachment_strings); break;
		case prop_id::background_clip:
		case prop_id::background_origin: keyword(background_box_strings); break;
		case prop_id::background_repeat: keyword(background_repeat_strings); break;
		case prop_id::box_sizing: keyword(box_sizing_strings); break;
		case prop_id::caption_side: keyword(caption_side_strings); break;
		case prop_id::clear: keyword(element_clear_strings); break;
		case prop_id::float_: keyword(element_float_strings); break;
		case prop_id::flex_direction: keyword(flex_direction_strings); break;
		case prop_id::flex_wrap: keyword(flex_wrap_strings); break;
		case prop_id::justify_content: keyword(flex_justify_content_strings); break;
		case prop_id::list_style_position: keyword(list_style_position_strings); break;
		case prop_id::list_style_type: keyword(list_style_type_strings); break;
		case prop_id::overflow: keyword(overflow_strings); break;
		case prop_id::text_transform: keyword(text_transform_strings); break;
		case prop_id::vertical_align: keyword(vertical_align_strings); break;
		case prop_id::visibility: keyword(visibility_strings); break;
		case prop_id::potato_mask:
		case prop_id::flex_grow:
		case prop_id::flex_shrink: number(); break;
		case prop_id::z_index:
			// auto is the integer 0, as safe_stoi reads it.
			value.type = kind::number;
			value.number = static_cast<float>(safe_stoi(text));
			break;
		case prop_id::display:
			keyword(style_display_strings);
			if (value.keyword < 0)
			{
				if (is_equal(text, "grid")) value.keyword = css_display_grid;
				else if (is_equal(text, "inline-grid")) value.keyword = css_display_inline_grid;
				else if (is_equal(text, "flow-root")) value.keyword = css_display_flow_root;
				else if (is_equal(text, "contents")) value.keyword = css_display_contents;
			}
			break;
		case prop_id::position:
			keyword(element_position_strings);
			if (is_equal(text, "sticky")) value.keyword = element_position_relative;
			break;
		case prop_id::text_align:
			keyword(text_align_strings);
			if (is_equal(text, "start")) value.keyword = text_align_left;
			else if (is_equal(text, "end")) value.keyword = text_align_right;
			else if (is_equal(text, "-webkit-center")) value.keyword = text_align_center;
			break;
		case prop_id::white_space:
			keyword(white_space_strings);
			if (is_equal(text, "break-spaces")) value.keyword = white_space_pre_wrap;
			break;
		case prop_id::font_style:
			value.type = kind::keyword;
			value.keyword = is_equal(text, "italic") || starts(text, "oblique") ? 1 : 0;
			break;
		case prop_id::font_weight:
			// A weight, or bolder (keyword 0) or lighter (1), which depend on the parent's. Anything else keeps it.
			if (is_equal(text, "normal"))
			{
				value.type = kind::number;
				value.number = 400;
			}
			else if (is_equal(text, "bold"))
			{
				value.type = kind::number;
				value.number = 700;
			}
			else if (is_equal(text, "bolder") || is_equal(text, "lighter"))
			{
				value.type = kind::keyword;
				value.keyword = is_equal(text, "bolder") ? 0 : 1;
			}
			else if (const int weight = safe_stoi(text, 0); weight > 0)
			{
				value.type = kind::number;
				value.number = static_cast<float>(std::clamp(weight, 1, 1000));
			}
			break;
		default: break;
		}
		return value;
	}

	std::string substitute_var_references(const std::string_view value,
	                                      const std::function<std::string(const std::string&)>& resolve)
	{
		// The overwhelming majority of values hold no var(), so stop here.
		if (value.find("var(") == std::string_view::npos) return std::string(value);

		std::string result(value);

		// Resolve var() references (handles nested var() via re-scanning)
		auto var_pos = result.find("var(");
		int var_depth = 0;
		constexpr int max_var_depth = 32;
		std::set<std::string> seen_vars;

		while (var_pos != std::string::npos && var_depth < max_var_depth)
		{
			var_depth++;
			const auto close = find_close_bracket(result, var_pos + 3);

			if (close == std::string::npos) break;

			auto var_content = result.substr(var_pos + 4, close - var_pos - 4);
			std::string var_name;
			std::string fallback;

			const auto comma = var_content.find_first_of(',');

			if (comma != std::string::npos)
			{
				var_name = var_content.substr(0, comma);
				fallback = var_content.substr(comma + 1);
				trim(var_name);
				trim(fallback);
			}
			else
			{
				var_name = var_content;
				trim(var_name);
			}

			std::string resolved;

			if (!var_name.empty() && var_name.size() > 2 && var_name[0] == '-' && var_name[1] == '-')
			{
				// Detect cycles: if we have already resolved this name, fall through
				// to the fallback to avoid infinite expansion (e.g. --a: var(--a)).
				if (!seen_vars.insert(var_name).second) resolved.clear();
				else resolved = resolve(var_name);
			}

			if (resolved.empty()) resolved = fallback;

			result.replace(var_pos, close + 1 - var_pos, resolved);
			var_pos = result.find("var(", var_pos);
		}

		return result;
	}

	void declared_values::add(const style& rules)
	{
		for (const auto& d : rules.declarations())
		{
			const auto it = std::lower_bound(m_values.begin(), m_values.end(), d.id,
			                                 [](const declaration* e, const prop_id id) { return e->id < id; });
			if (it != m_values.end() && (*it)->id == d.id)
			{
				if (!(*it)->important || d.important) *it = &d;
			}
			else
			{
				m_values.insert(it, &d);
			}
		}
		for (const auto& [key, value] : rules.custom_properties())
		{
			m_custom[key] = value;
		}
	}

	const declaration* declared_values::find(const prop_id id) const
	{
		const auto it = std::lower_bound(m_values.begin(), m_values.end(), id,
		                                 [](const declaration* e, const prop_id v) { return e->id < v; });
		return it != m_values.end() && (*it)->id == id ? *it : nullptr;
	}

	std::string_view declared_values::find_custom(const std::string& lowered_name) const
	{
		const auto it = m_custom.find(lowered_name);
		return it == m_custom.end() ? std::string_view() : std::string_view(it->second);
	}

	std::string_view style::get_custom_property(const std::string_view name) const
	{
		if (m_custom.empty()) return {};
		// Declaration names are lowercased as they are parsed, custom ones included.
		std::string key(name);
		for (auto& c : key) c = static_cast<char>(ascii_lower(static_cast<unsigned char>(c)));
		return find_custom(key);
	}

	std::string_view style::find_custom(const std::string& lowered_name) const
	{
		const auto it = m_custom.find(lowered_name);
		return it == m_custom.end() ? std::string_view() : std::string_view(it->second);
	}

	static void should_map_every_property_id()
	{
		const auto names = split_string(prop_id_strings, ';');
		should::equal(static_cast<int>(prop_id::count), static_cast<int>(names.size()), "prop_id table size");

		for (size_t i = 0; i < names.size(); ++i)
		{
			should::equal(static_cast<int>(i), static_cast<int>(prop_from_name(names[i])), names[i].c_str());
		}

		should::equal(static_cast<int>(prop_id::unknown), static_cast<int>(prop_from_name("box-shadow")), "unknown");
	}

	void register_style_tests(tests& t)
	{
		t.register_test("Style: property id table", should_map_every_property_id);
	}

	void style::parse(const std::string& txt, const std::string& baseurl)
	{
		const auto declarations = split_string(txt, ';');

		for (const auto& decl : declarations)
		{
			parse_property(decl, baseurl);
		}
	}

	void style::parse_property(const std::string& txt, const std::string& baseurl)
	{
		const auto pos = txt.find_first_of(':');

		if (pos != std::string::npos)
		{
			const auto name = txt.substr(0, pos);
			auto val = txt.substr(pos + 1);

			trim(val);

			parse_property(trim_lower(name), val, baseurl);
		}
	}

	void style::parse_property(const std::string& name, const std::string& val, const std::string& baseurl)
	{
		if (!name.empty() && !val.empty())
		{
			const auto pos = val.find_first_of('!');

			if (pos == std::string::npos)
			{
				add_property(name, val, baseurl, false);
			}
			else
			{
				auto left = val.substr(0, pos);
				const auto right = val.substr(pos + 1);

				trim(left);

				add_property(name, left, baseurl, is_equal(right, "important"));
			}
		}
	}

	void style::combine(const style& src)
	{
		for (const auto& e : src.m_props)
		{
			add_parsed_property(e.id, e.value, e.important);
		}

		for (const auto& [key, value] : src.m_custom)
		{
			m_custom[key] = value;
		}
	}

	void style::add_property(const std::string& name, const std::string& val, const std::string& baseurl,
	                         const bool important)
	{
		if (name.empty() || val.empty())
		{
			return;
		}

		// Add baseurl for background image
		if (name == "background-image")
		{
			add_parsed_property(name, val, important);

			if (!baseurl.empty())
			{
				add_parsed_property("background-image-baseurl", baseurl, important);
			}
		}
		// Parse border spacing properties
		else if (name == "border-spacing")
		{
			const auto tokens = split_string(val);

			if (tokens.size() == 1)
			{
				add_property("-potato-border-spacing-x", tokens[0], baseurl, important);
				add_property("-potato-border-spacing-y", tokens[0], baseurl, important);
			}
			else if (tokens.size() == 2)
			{
				add_property("-potato-border-spacing-x", tokens[0], baseurl, important);
				add_property("-potato-border-spacing-y", tokens[1], baseurl, important);
			}
		}
		// Parse borders shorthand properties
		else if (name == "border")
		{
			const auto tokens = split_string(val, " ");

			for (const auto& tok : tokens)
			{
				const auto idx = value_index(tok, border_style_strings, -1);

				if (idx >= 0)
				{
					add_property("border-left-style", tok, baseurl, important);
					add_property("border-right-style", tok, baseurl, important);
					add_property("border-top-style", tok, baseurl, important);
					add_property("border-bottom-style", tok, baseurl, important);
				}
				else
				{
					if (web_color::is_color(tok))
					{
						add_property("border-left-color", tok, baseurl, important);
						add_property("border-right-color", tok, baseurl, important);
						add_property("border-top-color", tok, baseurl, important);
						add_property("border-bottom-color", tok, baseurl, important);
					}
					else
					{
						add_property("border-left-width", tok, baseurl, important);
						add_property("border-right-width", tok, baseurl, important);
						add_property("border-top-width", tok, baseurl, important);
						add_property("border-bottom-width", tok, baseurl, important);
					}
				}
			}
		}
		// Parse border radius shorthand properties
		else if (name == "border-bottom-left-radius" || name == "border-bottom-right-radius" ||
		         name == "border-top-right-radius" || name == "border-top-left-radius")
		{
			const auto tokens = split_string(val);
			add_property(name + "-x", tokens[0], baseurl, important);
			add_property(name + "-y", tokens.size() >= 2 ? tokens[1] : tokens[0], baseurl, important);
		}
		// Parse border-radius shorthand properties
		else if (name == "border-radius")
		{
			const auto tokens = split_string(val, '/');
			if (tokens.size() == 1)
			{
				add_property("border-radius-x", tokens[0], baseurl, important);
				add_property("border-radius-y", tokens[0], baseurl, important);
			}
			else if (tokens.size() >= 2)
			{
				add_property("border-radius-x", tokens[0], baseurl, important);
				add_property("border-radius-y", tokens[1], baseurl, important);
			}
		}
		else if (name == "border-radius-x" || name == "border-radius-y")
		{
			const auto tokens = split_string(val);
			const auto axis = name.substr(name.size() - 1); // "x" or "y"
			const char* corners[] = {"border-top-left-radius-", "border-top-right-radius-",
			                         "border-bottom-right-radius-", "border-bottom-left-radius-"};
			// CSS box model: 1 value = all, 2 = top-left/bottom-right + top-right/bottom-left, 3 = top-left + top-right/bottom-left + bottom-right, 4 = each
			size_t idx[] = {0, 0, 0, 0};
			if (tokens.size() == 1)
			{
				idx[0] = idx[1] = idx[2] = idx[3] = 0;
			}
			else if (tokens.size() == 2)
			{
				idx[0] = 0;
				idx[1] = 1;
				idx[2] = 0;
				idx[3] = 1;
			}
			else if (tokens.size() == 3)
			{
				idx[0] = 0;
				idx[1] = 1;
				idx[2] = 2;
				idx[3] = 1;
			}
			else if (tokens.size() >= 4)
			{
				idx[0] = 0;
				idx[1] = 1;
				idx[2] = 2;
				idx[3] = 3;
			}
			for (int i = 0; i < 4; i++)
			{
				add_property(std::string(corners[i]) + axis, tokens[idx[i]], baseurl, important);
			}
		}
		// Parse list-style shorthand properties
		else if (name == "list-style")
		{
			add_parsed_property("list-style-type", "disc", important);
			add_parsed_property("list-style-position", "outside", important);
			add_parsed_property("list-style-image", empty, important);
			add_parsed_property("list-style-image-baseurl", empty, important);

			const auto tokens = split_string(val, " ");

			for (const auto& tok : tokens)
			{
				int idx = value_index(tok, list_style_type_strings, -1);
				if (idx >= 0)
				{
					add_parsed_property("list-style-type", tok, important);
				}
				else
				{
					idx = value_index(tok, list_style_position_strings, -1);
					if (idx >= 0)
					{
						add_parsed_property("list-style-position", tok, important);
					}
					else if (starts(tok, "url"))
					{
						add_parsed_property("list-style-image", tok, important);
						if (!baseurl.empty())
						{
							add_parsed_property("list-style-image-baseurl", baseurl, important);
						}
					}
				}
			}
		}
		// Add baseurl for background image
		else if (name == "list-style-image")
		{
			add_parsed_property(name, val, important);
			if (!baseurl.empty())
			{
				add_parsed_property("list-style-image-baseurl", baseurl, important);
			}
		}
		// Parse background shorthand properties
		else if (name == "background")
		{
			parse_short_background(val, baseurl, important);
		}
		// Masks are not drawn. An icon drawn as a mask is its background colour cut to the mask's shape, so the
		// element keeps a note that it has one and paints no background, rather than a solid block of colour.
		else if (name == "mask-image" || name == "-webkit-mask-image" || name == "mask" || name == "-webkit-mask")
		{
			const bool masked = val.find("url(") != std::string::npos || val.find("gradient(") != std::string::npos;
			add_parsed_property(prop_id::potato_mask, masked ? "1" : "0", important);
		}
		// Parse margin and padding shorthand properties
		else if (name == "margin" || name == "padding")
		{
			const auto tokens = split_string(val);
			if (tokens.size() >= 4)
			{
				add_parsed_property(name + "-top", tokens[0], important);
				add_parsed_property(name + "-right", tokens[1], important);
				add_parsed_property(name + "-bottom", tokens[2], important);
				add_parsed_property(name + "-left", tokens[3], important);
			}
			else if (tokens.size() == 3)
			{
				add_parsed_property(name + "-top", tokens[0], important);
				add_parsed_property(name + "-right", tokens[1], important);
				add_parsed_property(name + "-left", tokens[1], important);
				add_parsed_property(name + "-bottom", tokens[2], important);
			}
			else if (tokens.size() == 2)
			{
				add_parsed_property(name + "-top", tokens[0], important);
				add_parsed_property(name + "-bottom", tokens[0], important);
				add_parsed_property(name + "-right", tokens[1], important);
				add_parsed_property(name + "-left", tokens[1], important);
			}
			else if (tokens.size() == 1)
			{
				add_parsed_property(name + "-top", tokens[0], important);
				add_parsed_property(name + "-bottom", tokens[0], important);
				add_parsed_property(name + "-right", tokens[0], important);
				add_parsed_property(name + "-left", tokens[0], important);
			}
		}
		// Parse border-* shorthand properties
		else if (name == "border-left" || name == "border-right" || name == "border-top" || name == "border-bottom")
		{
			parse_short_border(name, val, important);
		}
		// Parse border-width/style/color shorthand properties
		else if (name == "border-width")
		{
			parse_border_style("width", val, important);
		}
		else if (name == "border-style")
		{
			parse_border_style("style", val, important);
		}
		else if (name == "border-color")
		{
			parse_border_style("color", val, important);
		}
		// Parse font shorthand properties
		else if (name == "font")
		{
			parse_short_font(val, important);
		}
		// Handle text-decoration as shorthand
		else if (name == "text-decoration")
		{
			add_parsed_property("text-decoration", val, important);
		}
		// Handle overflow shorthand (overflow-x and overflow-y)
		else if (name == "overflow")
		{
			const auto tokens = split_string(val);
			if (tokens.size() == 1)
			{
				add_parsed_property(name, tokens[0], important);
			}
			else if (tokens.size() >= 2)
			{
				add_parsed_property(name, tokens[0], important);
			}
		}
		// Flex container properties
		else if (name == "flex-direction" || name == "flex-wrap" || name == "align-items" || name == "align-self" ||
		         name == "justify-content")
		{
			add_parsed_property(name, val, important);
		}
		// Flex item properties
		else if (name == "flex-grow" || name == "flex-shrink" || name == "flex-basis")
		{
			add_parsed_property(name, val, important);
		}
		// Flex shorthand
		else if (name == "flex")
		{
			const auto tokens = split_string(val);
			if (val == "none")
			{
				add_parsed_property("flex-grow", "0", important);
				add_parsed_property("flex-shrink", "0", important);
				add_parsed_property("flex-basis", "auto", important);
			}
			else if (val == "auto")
			{
				add_parsed_property("flex-grow", "1", important);
				add_parsed_property("flex-shrink", "1", important);
				add_parsed_property("flex-basis", "auto", important);
			}
			else if (tokens.size() == 1)
			{
				add_parsed_property("flex-grow", tokens[0], important);
				add_parsed_property("flex-shrink", "1", important);
				add_parsed_property("flex-basis", "0", important);
			}
			else if (tokens.size() == 2)
			{
				add_parsed_property("flex-grow", tokens[0], important);
				add_parsed_property("flex-shrink", tokens[1], important);
				add_parsed_property("flex-basis", "0", important);
			}
			else if (tokens.size() >= 3)
			{
				add_parsed_property("flex-grow", tokens[0], important);
				add_parsed_property("flex-shrink", tokens[1], important);
				add_parsed_property("flex-basis", tokens[2], important);
			}
		}
		// Flex-flow shorthand
		else if (name == "flex-flow")
		{
			const auto tokens = split_string(val);
			for (const auto& tok : tokens)
			{
				if (value_index(tok, flex_direction_strings, -1) >= 0)
					add_parsed_property("flex-direction", tok, important);
				else if (value_index(tok, flex_wrap_strings, -1) >= 0) add_parsed_property("flex-wrap", tok, important);
			}
		}
		// Gap properties: gap sets both, and is kept whole for flex layout
		else if (name == "gap" || name == "grid-gap")
		{
			const auto tokens = split_string(val);
			if (!tokens.empty())
			{
				add_parsed_property("gap", tokens[0], important);
				add_parsed_property("row-gap", tokens[0], important);
				add_parsed_property("column-gap", tokens.size() > 1 ? tokens[1] : tokens[0], important);
			}
		}
		else if (name == "grid-row-gap" || name == "grid-column-gap")
		{
			add_parsed_property(name.substr(5), val, important);
		}
		// Grid placement: "a / b" for a row or column, "row-start / column-start / row-end / column-end" for an
		// area. A lone name stands for every edge of the area it names.
		else if (name == "grid-row" || name == "grid-column")
		{
			const auto parts = split_string(val, '/');
			const auto start = trimmed(parts.empty() ? val : parts[0]);
			auto end = parts.size() > 1 ? trimmed(parts[1]) : std::string("auto");
			if (parts.size() < 2 && !start.empty() && std::isalpha(static_cast<unsigned char>(start[0])) &&
			    start != "auto" && !starts(start, "span"))
				end = start;
			add_parsed_property(name + "-start", start, important);
			add_parsed_property(name + "-end", end, important);
		}
		else if (name == "grid-area")
		{
			auto parts = split_string(val, '/');
			for (auto& part : parts) trim(part);
			if (parts.empty()) parts.push_back(val);
			const auto is_name = [](const std::string& part)
			{
				return !part.empty() && std::isalpha(static_cast<unsigned char>(part[0])) && part != "auto" &&
				       !starts(part, "span");
			};
			// An edge left out repeats the name of its opposite start edge, or is auto.
			const auto& row_start = parts[0];
			const auto column_start = parts.size() > 1 ? parts[1] : is_name(row_start) ? row_start : "auto";
			const auto row_end = parts.size() > 2 ? parts[2] : is_name(row_start) ? row_start : "auto";
			const auto column_end = parts.size() > 3 ? parts[3] : is_name(column_start) ? column_start : "auto";
			add_parsed_property("grid-row-start", row_start, important);
			add_parsed_property("grid-column-start", column_start, important);
			add_parsed_property("grid-row-end", row_end, important);
			add_parsed_property("grid-column-end", column_end, important);
		}
		// "rows / columns", where the rows may carry the area strings: "'a b' auto 'c d' 1fr / 10em 1fr".
		else if (name == "grid-template")
		{
			parse_grid_template(val, important);
		}
		else if (name == "grid-template-areas")
		{
			// Kept with its quotes: add_parsed_property(name, ...) strips a value's outer double quotes.
			add_parsed_property(prop_id::grid_template_areas, val, important);
		}
		else if (name == "grid-template-columns" || name == "grid-template-rows" || name == "grid-auto-flow" ||
		         name == "grid-auto-rows" || name == "grid-auto-columns")
		{
			add_parsed_property(name, val, important);
		}
		else
		{
			add_parsed_property(name, val, important);
		}
	}

	void style::parse_short_border(const std::string& key, const std::string& val, const bool important)
	{
		const auto tokens = split_string(val, " ");

		if (tokens.size() >= 3)
		{
			add_parsed_property(key + "-width", tokens[0], important);
			add_parsed_property(key + "-style", tokens[1], important);
			add_parsed_property(key + "-color", tokens[2], important);
		}
		else if (tokens.size() == 2)
		{
			if (isdigit(tokens[0][0]) || value_index(val, border_width_strings) >= 0)
			{
				add_parsed_property(key + "-width", tokens[0], important);
				add_parsed_property(key + "-style", tokens[1], important);
			}
			else
			{
				add_parsed_property(key + "-style", tokens[0], important);
				add_parsed_property(key + "-color", tokens[1], important);
			}
		}
	}

	void style::parse_border_style(const char* style, const std::string& val, const bool important)
	{
		static const std::string key("border");

		const auto tokens = split_string(val);

		if (tokens.size() >= 4)
		{
			add_parsed_property(key + "-top-" + style, tokens[0], important);
			add_parsed_property(key + "-right-" + style, tokens[1], important);
			add_parsed_property(key + "-bottom-" + style, tokens[2], important);
			add_parsed_property(key + "-left-" + style, tokens[3], important);
		}
		else if (tokens.size() == 3)
		{
			add_parsed_property(key + "-top-" + style, tokens[0], important);
			add_parsed_property(key + "-right-" + style, tokens[1], important);
			add_parsed_property(key + "-left-" + style, tokens[1], important);
			add_parsed_property(key + "-bottom-" + style, tokens[2], important);
		}
		else if (tokens.size() == 2)
		{
			add_parsed_property(key + "-top-" + style, tokens[0], important);
			add_parsed_property(key + "-bottom-" + style, tokens[0], important);
			add_parsed_property(key + "-right-" + style, tokens[1], important);
			add_parsed_property(key + "-left-" + style, tokens[1], important);
		}
		else if (tokens.size() == 1)
		{
			add_parsed_property(key + "-top-" + style, tokens[0], important);
			add_parsed_property(key + "-bottom-" + style, tokens[0], important);
			add_parsed_property(key + "-right-" + style, tokens[0], important);
			add_parsed_property(key + "-left-" + style, tokens[0], important);
		}
	}

	void style::parse_short_background(const std::string& val, const std::string& baseurl, const bool important)
	{
		add_parsed_property("background-color", "transparent", important);
		add_parsed_property("background-image", empty, important);
		add_parsed_property("background-image-baseurl", empty, important);
		add_parsed_property("background-repeat", "repeat", important);
		add_parsed_property("background-origin", "padding-box", important);
		add_parsed_property("background-clip", "border-box", important);
		add_parsed_property("background-attachment", "scroll", important);

		if (val == "none")
		{
			return;
		}

		const auto tokens = split_string(val, " ");
		auto origin_found = false;
		auto clip_found = false;
		std::string last_box;

		for (const auto& tok : tokens)
		{
			if (web_color::is_color(tok))
			{
				add_parsed_property("background-color", tok, important);
			}
			else if (tok.substr(0, 3) == "url")
			{
				add_parsed_property("background-image", tok, important);
				if (!baseurl.empty())
				{
					add_parsed_property("background-image-baseurl", baseurl, important);
				}
			}
			else if (value_in_list(tok, background_repeat_strings))
			{
				add_parsed_property("background-repeat", tok, important);
			}
			else if (value_in_list(tok, background_attachment_strings))
			{
				add_parsed_property("background-attachment", tok, important);
			}
			else if (value_in_list(tok, background_box_strings))
			{
				if (!origin_found)
				{
					add_parsed_property("background-origin", tok, important);
					origin_found = true;
					last_box = tok;
				}
				else
				{
					add_parsed_property("background-clip", tok, important);
					clip_found = true;
				}
			}
			else if (value_in_list(tok, "left;right;top;bottom;center") || isdigit(tok[0]) || tok[0] == '-' ||
			         tok[0] == '.' || tok[0] == '+')
			{
				if (auto* e = find(prop_id::background_position))
				{
					e->value += " ";
					e->value += tok;
				}
				else
				{
					add_parsed_property("background-position", tok, important);
				}
			}
		}

		// Per CSS spec: if only one <box> value is given in the background shorthand,
		// it applies to both background-origin and background-clip.
		if (origin_found && !clip_found)
		{
			add_parsed_property("background-clip", last_box, important);
		}
	}

	void style::parse_short_font(const std::string& val, const bool important)
	{
		if (val == "inherit" || val == "initial" || val == "unset")
		{
			add_parsed_property("font-style", val, important);
			add_parsed_property("font-variant", val, important);
			add_parsed_property("font-weight", val, important);
			add_parsed_property("font-size", val, important);
			add_parsed_property("line-height", val, important);
			add_parsed_property("font-family", val, important);
			return;
		}

		add_parsed_property("font-style", "normal", important);
		add_parsed_property("font-variant", "normal", important);
		add_parsed_property("font-weight", "normal", important);
		add_parsed_property("font-size", "medium", important);
		add_parsed_property("line-height", "normal", important);

		const auto tokens = split_string(val, " ", "\"");

		int idx = 0;
		bool is_family = false;
		std::string font_family;

		for (const auto& tok : tokens)
		{
			idx = value_index(tok, font_style_strings);

			if (!is_family)
			{
				if (idx >= 0)
				{
					if (idx == 0)
					{
						add_parsed_property("font-weight", tok, important);
						add_parsed_property("font-variant", tok, important);
						add_parsed_property("font-style", tok, important);
					}
					else
					{
						add_parsed_property("font-style", tok, important);
					}
				}
				else
				{
					if (value_in_list(tok, font_weight_strings))
					{
						add_parsed_property("font-weight", tok, important);
					}
					else
					{
						if (value_in_list(tok, font_variant_strings))
						{
							add_parsed_property("font-variant", tok, important);
						}
						else if (isdigit(tok[0]))
						{
							auto szlh = split_string(tok, '/');

							if (szlh.size() == 1)
							{
								add_parsed_property("font-size", szlh[0], important);
							}
							else if (szlh.size() >= 2)
							{
								add_parsed_property("font-size", szlh[0], important);
								add_parsed_property("line-height", szlh[1], important);
							}
						}
						else
						{
							is_family = true;
							font_family += tok;
						}
					}
				}
			}
			else
			{
				font_family += tok;
			}
		}

		add_parsed_property("font-family", font_family, important);
	}

	void style::parse_grid_template(const std::string& val, const bool important)
	{
		const auto value = trimmed(val);
		if (value == "none")
		{
			add_parsed_property(prop_id::grid_template_rows, "none", important);
			add_parsed_property(prop_id::grid_template_columns, "none", important);
			add_parsed_property(prop_id::grid_template_areas, "none", important);
			return;
		}

		const auto parts = split_string(value, '/');
		const auto rows = trimmed(parts.empty() ? value : parts[0]);
		const auto columns = parts.size() > 1 ? trimmed(parts[1]) : std::string("none");

		if (rows.find_first_of("\"'") == std::string::npos)
		{
			add_parsed_property(prop_id::grid_template_rows, rows, important);
			add_parsed_property(prop_id::grid_template_areas, "none", important);
		}
		else
		{
			// Each area string may be followed by its row's size, auto when it is not.
			std::string areas;
			std::string sizes;
			bool sized = true;
			for (const auto& token : split_string(rows, ' '))
			{
				if (token.empty()) continue;
				if (token.front() == '"' || token.front() == '\'')
				{
					if (!sized) sizes += " auto";
					areas += " " + token;
					sized = false;
				}
				else if (token.front() != '[')
				{
					sizes += " " + token;
					sized = true;
				}
			}
			if (!sized) sizes += " auto";
			add_parsed_property(prop_id::grid_template_areas, trimmed(areas), important);
			add_parsed_property(prop_id::grid_template_rows, trimmed(sizes), important);
		}
		add_parsed_property(prop_id::grid_template_columns, columns, important);
	}

	void style::add_parsed_property(const std::string& name, const std::string& val_in, const bool important)
	{
		std::string_view val = val_in;

		// unquot: but content's quotes are what tell its text from its keywords and functions
		if (val.size() > 1 && val.front() == val.back() && val.front() == '"' && name != "content")
		{
			val.remove_prefix(1);
			val.remove_suffix(1);
		}

		if (name.starts_with("--"))
		{
			m_custom[name] = val;
			return;
		}

		add_parsed_property(prop_from_name(name), val, important);
	}

	void style::add_parsed_property(const prop_id id, const std::string_view val, const bool important)
	{
		if (id == prop_id::unknown)
		{
			return;
		}

		const auto it = std::lower_bound(m_props.begin(), m_props.end(), id,
		                                 [](const declaration& e, const prop_id v) { return e.id < v; });

		if (it != m_props.end() && it->id == id)
		{
			if (!it->important || important)
			{
				it->value = val;
				it->important = important;
				it->parsed = parse_css_value(id, val);
			}
			return;
		}

		m_props.insert(it, declaration{id, important, std::string(val), parse_css_value(id, val)});
	}

	void style::remove_property(const std::string& name, const bool important)
	{
		const auto id = prop_from_name(name);
		const auto it = std::lower_bound(m_props.begin(), m_props.end(), id,
		                                 [](const declaration& e, const prop_id v) { return e.id < v; });

		if (it != m_props.end() && it->id == id && (!it->important || important))
		{
			m_props.erase(it);
		}
	}

	namespace
	{
		bool is_media_space(const char c)
		{
			return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
		}

		std::string_view trim_view(std::string_view text)
		{
			while (!text.empty() && is_media_space(text.front())) text.remove_prefix(1);
			while (!text.empty() && is_media_space(text.back())) text.remove_suffix(1);
			return text;
		}

		// A length in a media query, in CSS pixels: em and rem are the initial 16px, and calc() is resolved.
		bool media_length(const std::string_view text, float& px)
		{
			css_length length;
			length.fromString(std::string(text));
			if (length.is_calc())
			{
				px = static_cast<float>(length.calc_percent(0));
				return true;
			}
			if (length.is_predefined()) return false;
			const auto value = length.val();
			switch (length.units())
			{
			case css_units_none:
			case css_units_px: px = value; return true;
			case css_units_em:
			case css_units_rem: px = value * 16.0f; return true;
			case css_units_pt: px = value * 96.0f / 72.0f; return true;
			case css_units_pc: px = value * 16.0f; return true;
			case css_units_in: px = value * 96.0f; return true;
			case css_units_cm: px = value * 96.0f / 2.54f; return true;
			case css_units_mm: px = value * 96.0f / 25.4f; return true;
			default: return false;
			}
		}

		// "16/9", "16 / 9" or "1.78".
		bool media_ratio(const std::string_view text, float& ratio)
		{
			const auto slash = text.find('/');
			const auto numerator = safe_stof(std::string(trim_view(text.substr(0, slash))), -1.0f);
			const auto denominator = slash == std::string_view::npos
			                             ? 1.0f
			                             : safe_stof(std::string(trim_view(text.substr(slash + 1))), -1.0f);
			if (numerator < 0 || denominator <= 0) return false;
			ratio = numerator / denominator;
			return true;
		}

		// "2dppx", "2x", "192dpi" or "75dpcm", in dots per CSS inch.
		bool media_resolution(const std::string_view text, float& dpi)
		{
			char* end = nullptr;
			const std::string value(text);
			const auto number = std::strtof(value.c_str(), &end);
			if (end == value.c_str()) return false;
			const std::string_view unit(end);
			if (is_equal(unit, "dpi")) dpi = number;
			else if (is_equal(unit, "dpcm")) dpi = number * 2.54f;
			else if (is_equal(unit, "dppx") || is_equal(unit, "x")) dpi = number * 96.0f;
			else return false;
			return true;
		}

		bool is_discrete_feature(const media_feature feature)
		{
			return feature == media_feature_orientation || feature >= media_feature_hover;
		}

		// The value given a feature, in the feature's own terms. False when it cannot be read as one.
		bool media_value(media_query_expression& expr, const std::string_view text)
		{
			const auto value = trim_view(text);
			if (value.empty()) return false;
			if (is_discrete_feature(expr.feature))
			{
				expr.keyword = value;
				return true;
			}
			switch (expr.feature)
			{
			case media_feature_aspect_ratio:
			case media_feature_device_aspect_ratio: return media_ratio(value, expr.number);
			case media_feature_resolution: return media_resolution(value, expr.number);
			case media_feature_color:
			case media_feature_color_index:
			case media_feature_monochrome:
			case media_feature_grid:
			{
				char* end = nullptr;
				const std::string number(value);
				expr.number = std::strtof(number.c_str(), &end);
				return end != number.c_str() && *end == 0;
			}
			default: return media_length(value, expr.number);
			}
		}

		// Reads a media query text, which is lowercase, by recursive descent.
		class media_reader
		{
			std::string_view m_text;
			size_t m_pos = 0;

		public:
			bool failed = false;

			explicit media_reader(const std::string_view text) : m_text(text) {}

			bool at_end()
			{
				skip_space();
				return m_pos >= m_text.size();
			}

			char peek()
			{
				skip_space();
				return m_pos < m_text.size() ? m_text[m_pos] : '\0';
			}

			std::string_view peek_word()
			{
				skip_space();
				auto end = m_pos;
				while (end < m_text.size() && (std::isalnum(static_cast<unsigned char>(m_text[end])) ||
				                               m_text[end] == '-' || m_text[end] == '_'))
					++end;
				return m_text.substr(m_pos, end - m_pos);
			}

			std::string_view take_word()
			{
				const auto word = peek_word();
				m_pos += word.size();
				return word;
			}

			bool take_word(const std::string_view word)
			{
				if (peek_word() != word) return false;
				m_pos += word.size();
				return true;
			}

			// The text inside the next "( ... )", its own parentheses balanced.
			std::optional<std::string_view> take_group()
			{
				if (peek() != '(') return std::nullopt;
				int depth = 0;
				for (auto i = m_pos; i < m_text.size(); ++i)
				{
					if (m_text[i] == '(') ++depth;
					else if (m_text[i] == ')' && --depth == 0)
					{
						const auto inner = m_text.substr(m_pos + 1, i - m_pos - 1);
						m_pos = i + 1;
						return inner;
					}
				}
				return std::nullopt;
			}

			// not <in-parens> | <in-parens> [and <in-parens>]* | <in-parens> [or <in-parens>]*
			media_condition condition()
			{
				if (take_word("not"))
				{
					media_condition negation;
					negation.type = media_condition::kind::negation;
					negation.terms.push_back(in_parens());
					return negation;
				}

				auto first = in_parens();
				const auto joiner = peek_word();
				if (joiner != "and" && joiner != "or") return first;

				media_condition joined;
				joined.type = joiner == "and" ? media_condition::kind::all_of : media_condition::kind::any_of;
				joined.terms.push_back(std::move(first));
				while (take_word(joiner)) joined.terms.push_back(in_parens());
				return joined;
			}

		private:
			void skip_space()
			{
				while (m_pos < m_text.size() && is_media_space(m_text[m_pos])) ++m_pos;
			}

			media_condition in_parens()
			{
				const auto inner = take_group();
				if (!inner)
				{
					failed = true;
					return {};
				}
				const auto content = trim_view(*inner);
				media_reader nested(content);
				if (content.starts_with('(') || nested.peek_word() == "not")
				{
					auto result = nested.condition();
					if (nested.failed || !nested.at_end()) failed = true;
					return result;
				}
				return feature(content);
			}

			static std::optional<media_feature> feature_named(const std::string_view name)
			{
				const auto index = value_index(trim_view(name), media_feature_strings, -1);
				if (index < 0) return std::nullopt;
				return static_cast<media_feature>(index);
			}

			// "name: value", "name" alone, or a range: "name op value", "value op name", "value op name op value".
			media_condition feature(const std::string_view content)
			{
				media_condition result;
				const auto colon = content.find(':');
				if (colon != std::string_view::npos)
				{
					auto name = trim_view(content.substr(0, colon));
					auto comparison = media_comparison::equal;
					if (name.starts_with("min-")) comparison = media_comparison::at_least;
					else if (name.starts_with("max-")) comparison = media_comparison::at_most;
					if (comparison != media_comparison::equal) name.remove_prefix(4);

					const auto known = feature_named(name);
					if (!known || (comparison != media_comparison::equal && is_discrete_feature(*known)))
					{
						failed = true;
						return result;
					}
					result.test.feature = *known;
					result.test.comparison = comparison;
					if (!media_value(result.test, content.substr(colon + 1))) failed = true;
					return result;
				}

				// Split a range at its comparison operators, outside any calc().
				std::vector<std::string_view> parts;
				std::vector<std::string_view> operators;
				size_t start = 0;
				int depth = 0;
				for (size_t i = 0; i < content.size(); ++i)
				{
					const auto c = content[i];
					if (c == '(') ++depth;
					else if (c == ')') --depth;
					else if (depth == 0 && (c == '<' || c == '>' || c == '='))
					{
						const auto length = (c != '=' && i + 1 < content.size() && content[i + 1] == '=') ? 2 : 1;
						parts.push_back(content.substr(start, i - start));
						operators.push_back(content.substr(i, length));
						i += length - 1;
						start = i + 1;
					}
				}
				parts.push_back(content.substr(start));

				if (operators.empty())
				{
					const auto known = feature_named(content);
					if (!known) failed = true;
					else result.test.feature = *known;
					return result;
				}

				// "value op name" reads the operator from the feature's side.
				const auto compare = [](const std::string_view op, const bool feature_first)
				{
					if (op == "=") return media_comparison::equal;
					if (op == "<") return feature_first ? media_comparison::less : media_comparison::greater;
					if (op == "<=") return feature_first ? media_comparison::at_most : media_comparison::at_least;
					if (op == ">") return feature_first ? media_comparison::greater : media_comparison::less;
					return feature_first ? media_comparison::at_least : media_comparison::at_most;
				};

				const auto make_test = [&](const media_feature feature, const std::string_view op, const bool first,
				                           const std::string_view value)
				{
					media_condition test;
					test.test.feature = feature;
					test.test.comparison = compare(op, first);
					if (is_discrete_feature(feature) || !media_value(test.test, value)) failed = true;
					return test;
				};

				if (operators.size() == 1)
				{
					if (const auto known = feature_named(parts[0]))
						return make_test(*known, operators[0], true, parts[1]);
					if (const auto known = feature_named(parts[1]))
						return make_test(*known, operators[0], false, parts[0]);
					failed = true;
					return result;
				}

				const auto known = operators.size() == 2 ? feature_named(parts[1]) : std::nullopt;
				if (!known)
				{
					failed = true;
					return result;
				}
				result.type = media_condition::kind::all_of;
				result.terms.push_back(make_test(*known, operators[0], false, parts[0]));
				result.terms.push_back(make_test(*known, operators[1], true, parts[2]));
				return result;
			}
		};
	}

	std::shared_ptr<media_query> media_query::create_from_string(const std::string& str)
	{
		auto query = std::make_shared<media_query>();
		media_reader reader(str);

		if (reader.peek() != '(')
		{
			auto word = reader.take_word();
			if (word == "not" && reader.peek() == '(')
			{
				// "not (color)" is a condition, not a negated media type
				media_reader again(str);
				query->m_condition = again.condition();
				query->m_valid = !again.failed && again.at_end();
				return query;
			}
			if (word == "not" || word == "only")
			{
				query->m_not = word == "not";
				word = reader.take_word();
			}

			const auto type = value_index(word, media_type_strings, -1);
			if (type < 0)
			{
				query->m_valid = false;
				return query;
			}
			query->m_media_type = static_cast<media_type>(type);

			if (reader.at_end()) return query;
			if (!reader.take_word("and"))
			{
				query->m_valid = false;
				return query;
			}
		}

		query->m_condition = reader.condition();
		query->m_valid = !reader.failed && reader.at_end();
		return query;
	}

	bool media_query::check(const media_features& features) const
	{
		if (!m_valid) return false;

		bool result = m_media_type == media_type_all || m_media_type == features.type;
		if (result && m_condition) result = m_condition->check(features);
		return m_not ? !result : result;
	}

	bool media_condition::check(const media_features& features) const
	{
		switch (type)
		{
		case kind::test: return test.check(features);
		case kind::negation: return !terms.empty() && !terms.front().check(features);
		case kind::all_of:
			return std::ranges::all_of(terms, [&](const media_condition& term) { return term.check(features); });
		case kind::any_of:
			return std::ranges::any_of(terms, [&](const media_condition& term) { return term.check(features); });
		}
		return false;
	}

	//////////////////////////////////////////////////////////////////////////

	std::shared_ptr<media_query_list> media_query_list::create_from_string(
		const std::string& str, const std::shared_ptr<media_query_list>& outer)
	{
		auto list = std::make_shared<media_query_list>();
		const auto tokens = split_string(str, ',');

		for (const auto& tok : tokens)
		{
			const auto text = trim_lower(tok);
			if (text.empty()) continue;
			list->m_queries.push_back(media_query::create_from_string(text));
		}

		if (list->m_queries.empty()) return outer;

		list->m_outer = outer;
		return list;
	}

	bool media_query_list::check(const media_features& features) const
	{
		const bool matches = std::ranges::any_of(m_queries, [&](const auto& q) { return q->check(features); });
		return matches && (!m_outer || m_outer->check(features));
	}

	bool media_query_list::apply_media_features(const media_features& features)
	{
		const bool apply = check(features);
		const bool ret = apply != m_is_used;
		m_is_used = apply;
		return ret;
	}

	// A desktop browser's answers: a mouse that hovers, light colours, no scripting.
	bool media_query_expression::check(const media_features& features) const
	{
		float actual = 0;
		std::string_view discrete;

		switch (feature)
		{
		case media_feature_width: actual = static_cast<float>(features.width); break;
		case media_feature_height: actual = static_cast<float>(features.height); break;
		case media_feature_device_width: actual = static_cast<float>(features.device_width); break;
		case media_feature_device_height: actual = static_cast<float>(features.device_height); break;
		case media_feature_aspect_ratio:
			actual = features.height ? static_cast<float>(features.width) / static_cast<float>(features.height) : 0;
			break;
		case media_feature_device_aspect_ratio:
			actual = features.device_height
			             ? static_cast<float>(features.device_width) / static_cast<float>(features.device_height)
			             : 0;
			break;
		case media_feature_orientation: discrete = features.height >= features.width ? "portrait" : "landscape"; break;
		case media_feature_resolution: actual = static_cast<float>(features.resolution); break;
		case media_feature_color: actual = static_cast<float>(features.color); break;
		case media_feature_color_index: actual = static_cast<float>(features.color_index); break;
		case media_feature_monochrome: actual = static_cast<float>(features.monochrome); break;
		case media_feature_grid: actual = 0; break;
		case media_feature_hover:
		case media_feature_any_hover: discrete = "hover"; break;
		case media_feature_pointer:
		case media_feature_any_pointer: discrete = "fine"; break;
		case media_feature_prefers_color_scheme: discrete = "light"; break;
		case media_feature_prefers_reduced_motion:
		case media_feature_prefers_reduced_transparency:
		case media_feature_prefers_reduced_data:
		case media_feature_prefers_contrast: discrete = "no-preference"; break;
		case media_feature_forced_colors:
		case media_feature_inverted_colors:
		case media_feature_scripting: discrete = "none"; break;
		case media_feature_update: discrete = "fast"; break;
		case media_feature_display_mode: discrete = "browser"; break;
		case media_feature_overflow_block:
		case media_feature_overflow_inline: discrete = "scroll"; break;
		case media_feature_color_gamut: discrete = "srgb"; break;
		case media_feature_dynamic_range:
		case media_feature_video_dynamic_range: discrete = "standard"; break;
		}

		if (!discrete.empty())
		{
			if (comparison == media_comparison::boolean) return discrete != "none" && discrete != "no-preference";
			return comparison == media_comparison::equal && discrete == keyword;
		}

		// Ratios compare at the precision they are written to.
		const auto close = std::fabs(actual - number) < 0.001f;
		switch (comparison)
		{
		case media_comparison::boolean: return actual != 0;
		case media_comparison::equal: return close;
		case media_comparison::at_least: return actual >= number || close;
		case media_comparison::at_most: return actual <= number || close;
		case media_comparison::greater: return actual > number && !close;
		case media_comparison::less: return actual < number && !close;
		}
		return false;
	}

	void css_element_selector::parse_nth(const std::string& param, int& a, int& b)
	{
		a = 0;
		b = 0;

		std::string s;
		for (const auto c : param)
		{
			if (!is_space_char(c)) s += static_cast<char>(tolower(static_cast<unsigned char>(c)));
		}

		if (s == "odd")
		{
			a = 2;
			b = 1;
			return;
		}
		if (s == "even")
		{
			a = 2;
			return;
		}

		const auto n = s.find('n');
		if (n == std::string::npos)
		{
			b = safe_stoi(s);
			return;
		}

		const auto coefficient = s.substr(0, n);
		a = coefficient.empty() || coefficient == "+" ? 1 : coefficient == "-" ? -1 : safe_stoi(coefficient);
		b = safe_stoi(s.substr(n + 1));
	}

	void css_element_selector::parse(const std::string& text)
	{
		auto el_end = text.find_first_of(".#[:");

		m_tag = trim_lower(text.substr(0, el_end));

		while (el_end != std::string::npos)
		{
			if (text[el_end] == '.')
			{
				css_attribute_selector attribute;

				auto pos = text.find_first_of(".#[:", el_end + 1);
				attribute.val = text.substr(el_end + 1, pos - el_end - 1);
				attribute.condition = select_equal;
				attribute.attribute = "class";
				m_attrs.push_back(attribute);
				el_end = pos;
			}
			else if (text[el_end] == ':')
			{
				css_attribute_selector attribute;

				if (text[el_end + 1] == ':')
				{
					auto pos = text.find_first_of(".#[:", el_end + 2);
					attribute.val = trim_lower(text.substr(el_end + 2, pos - el_end - 2));
					attribute.condition = select_pseudo_element;
					attribute.attribute = "pseudo-el";
					m_attrs.push_back(attribute);
					el_end = pos;
				}
				else
				{
					auto pos = text.find_first_of(".#[:(", el_end + 1);
					if (pos != std::string::npos && text.at(pos) == '(')
					{
						pos = find_close_bracket(text, pos);
						if (pos != std::string::npos)
						{
							pos++;
						}
					}
					if (pos != std::string::npos)
					{
						attribute.val = trim_lower(text.substr(el_end + 1, pos - el_end - 1));
					}
					else
					{
						attribute.val = trim_lower(text.substr(el_end + 1));
					}

					if (attribute.val == "after" || attribute.val == "before")
					{
						attribute.condition = select_pseudo_element;
					}
					else
					{
						attribute.condition = select_pseudo_class;

						// Read the name and argument now rather than each time an element is matched.
						const auto open = attribute.val.find('(');
						const auto close = open == std::string::npos ? std::string::npos
						                                             : find_close_bracket(attribute.val, open);
						auto name = open == std::string::npos ? attribute.val : attribute.val.substr(0, open);
						trim(name);
						const auto param = open != std::string::npos && close != std::string::npos
						                       ? attribute.val.substr(open + 1, close - open - 1)
						                       : std::string();
						attribute.pseudo = value_index(name, pseudo_class_strings, -1);
						switch (attribute.pseudo)
						{
						case pseudo_class_nth_child:
						case pseudo_class_nth_of_type:
						case pseudo_class_nth_last_child:
						case pseudo_class_nth_last_of_type: parse_nth(param, attribute.nth_a, attribute.nth_b); break;
						case pseudo_class_not:
							attribute.negated = std::make_shared<css_element_selector>();
							attribute.negated->parse(param);
							break;
						case pseudo_class_is:
						case pseudo_class_where:
						{
							bool complex = false;
							std::vector<std::shared_ptr<css_element_selector>> list;
							int depth = 0;
							size_t from = 0;
							for (size_t at = 0; at <= param.size(); ++at)
							{
								const char c = at < param.size() ? param[at] : ',';
								if (c == '(' || c == '[') ++depth;
								else if (c == ')' || c == ']') --depth;
								else if (depth == 0 && c == ',')
								{
									auto part = param.substr(from, at - from);
									trim(part);
									from = at + 1;
									if (part.empty()) continue;
									if (part.find_first_of(" >+~") != std::string::npos)
									{
										// A combinator inside brackets or parentheses is not one.
										int inner = 0;
										for (const char p : part)
										{
											if (p == '(' || p == '[') ++inner;
											else if (p == ')' || p == ']') --inner;
											else if (inner == 0 && (p == ' ' || p == '>' || p == '+' || p == '~'))
												complex = true;
										}
									}
									auto compound = std::make_shared<css_element_selector>();
									compound->parse(part);
									list.push_back(std::move(compound));
								}
							}
							if (!complex) attribute.any_of = std::move(list);
						}
						break;
						default: break;
						}
					}
					attribute.attribute = "pseudo";
					m_attrs.push_back(attribute);
					el_end = pos;
				}
			}
			else if (text[el_end] == '#')
			{
				css_attribute_selector attribute;

				auto pos = text.find_first_of(".#[:", el_end + 1);
				attribute.val = text.substr(el_end + 1, pos - el_end - 1);
				attribute.condition = select_equal;
				attribute.attribute = "id";
				m_attrs.push_back(attribute);
				el_end = pos;
			}
			else if (text[el_end] == '[')
			{
				css_attribute_selector attribute;

				auto pos = text.find_first_of("]~=|$*^", el_end + 1);
				std::string attr = trim_lower(text.substr(el_end + 1, pos - el_end - 1));

				if (pos != std::string::npos)
				{
					if (text[pos] == ']')
					{
						attribute.condition = select_exists;
					}
					else if (text[pos] == '=')
					{
						attribute.condition = select_equal;
						pos++;
					}
					else if (text.substr(pos, 2) == "~=")
					{
						attribute.condition = select_contain_word;
						pos += 2;
					}
					else if (text.substr(pos, 2) == "|=")
					{
						attribute.condition = select_dash_match;
						pos += 2;
					}
					else if (text.substr(pos, 2) == "^=")
					{
						attribute.condition = select_start_str;
						pos += 2;
					}
					else if (text.substr(pos, 2) == "$=")
					{
						attribute.condition = select_end_str;
						pos += 2;
					}
					else if (text.substr(pos, 2) == "*=")
					{
						attribute.condition = select_contain_str;
						pos += 2;
					}
					else
					{
						attribute.condition = select_exists;
						pos += 1;
					}
					pos = text.find_first_not_of(" \t", pos);
					if (pos != std::string::npos)
					{
						if (text[pos] == '"' || text[pos] == '\'')
						{
							// Either quote; "mw:File/Thumb" and 'mw:File/Thumb' are the same value.
							const auto quote = text[pos];
							auto pos2 = text.find_first_of(quote, pos + 1);
							attribute.val = text.substr(pos + 1, pos2 == std::string::npos ? pos2 : pos2 - pos - 1);
							pos = pos2 == std::string::npos ? pos2 : text.find(']', pos2 + 1);
							if (pos != std::string::npos) pos++;
						}
						else if (text[pos] == ']')
						{
							pos++;
						}
						else
						{
							auto pos2 = text.find_first_of(']', pos + 1);
							attribute.val = text.substr(pos, pos2 == std::string::npos ? pos2 : pos2 - pos);
							// A trailing " i" asks for a case-insensitive match, which every match here is.
							if (attribute.val.size() > 2 && attribute.val.ends_with(" i"))
								attribute.val.resize(attribute.val.size() - 2);
							trim(attribute.val);
							pos = pos2 == std::string::npos ? pos2 : pos2 + 1;
						}
					}
				}
				else
				{
					attribute.condition = select_exists;
				}
				attribute.attribute = attr;
				m_attrs.push_back(attribute);
				el_end = pos;
			}
			else
			{
				el_end++;
			}

			el_end = text.find_first_of(".#[:", el_end);
		}
	}

	// Index of the rightmost combinator at nesting depth zero. Characters inside
	// ( ) or [ ] belong to a functional pseudo-class or an attribute selector, so
	// ":nth-child(2n+1)" must not be split at its '+'.
	static std::string::size_type find_last_combinator(const std::string& text)
	{
		auto found = std::string::npos;
		int depth = 0;

		for (std::string::size_type i = 0; i < text.size(); ++i)
		{
			const auto c = text[i];

			if (c == '(' || c == '[') ++depth;
			else if ((c == ')' || c == ']') && depth) --depth;
			else if (!depth && (c == ' ' || c == '\t' || c == '>' || c == '+' || c == '~')) found = i;
		}

		return found;
	}

	bool css_selector::parse(const std::string& text)
	{
		if (text.empty())
		{
			return false;
		}

		const auto split = find_last_combinator(text);

		if (split == std::string::npos)
		{
			m_right.parse(trim_lower(text));
			return true;
		}

		m_right.parse(trim_lower(text.substr(split + 1)));

		// The combinator is whatever sits in the run of whitespace and operator
		// characters between the two compounds, so "a>b" and "a > b" agree.
		auto left = text.substr(0, split + 1);

		while (!left.empty())
		{
			const auto c = left.back();

			if (c == '>') m_combinator = combinator_child;
			else if (c == '+') m_combinator = combinator_adjacent_sibling;
			else if (c == '~') m_combinator = combinator_general_sibling;
			else if (c != ' ' && c != '\t') break;

			left.pop_back();
		}

		if (!left.empty())
		{
			m_left = std::make_shared<css_selector>(nullptr, std::shared_ptr<media_query_list>());

			if (!m_left->parse(trim_lower(left)))
			{
				return false;
			}
		}

		return true;
	}

	// A compound selector's specificity: :where() adds nothing, and :is() its most specific argument's.
	static int compound_specificity(const css_element_selector& compound)
	{
		int specificity = !compound.m_tag.empty() && compound.m_tag != "*" ? 0x0001 : 0;
		for (const auto& a : compound.m_attrs)
		{
			if (a.attribute == "id")
			{
				specificity += 0x0100;
			}
			else if (a.attribute == "class")
			{
				auto tokens = split_string(a.val);
				specificity += static_cast<int>(tokens.size()) * 0x0010;
			}
			else if (a.condition == select_pseudo_element)
			{
				specificity += 0x0001;
			}
			else if (a.pseudo == pseudo_class_where)
			{
			}
			else if (a.pseudo == pseudo_class_is)
			{
				int most = 0;
				for (const auto& argument : a.any_of) most = std::max(most, compound_specificity(*argument));
				specificity += most;
			}
			else
			{
				specificity += 0x0010;
			}
		}
		return specificity;
	}

	void css_selector::calc_specificity()
	{
		m_specificity += compound_specificity(m_right);

		if (m_left)
		{
			m_left->calc_specificity();
			m_specificity += m_left->m_specificity;
		}
	}

	void css_selector::add_media_to_doc(const std::shared_ptr<document>& doc) const
	{
		if (m_media_query && doc)
		{
			doc->add_media_list(m_media_query);
		}
	}

	void css::parse_user_agent_stylesheet(const std::string& str, document& doc,
	                                      std::shared_ptr<media_query_list>& media)
	{
		m_parsing_user_agent = true;
		parse_stylesheet(str, empty, doc, media, 0);
		m_parsing_user_agent = false;
	}

	// sheet is the stylesheet's place in document order, or -1 inside an at-rule, which keeps its sheet's.
	void css::parse_stylesheet(const std::string& str, const std::string& baseurl, document& doc,
	                           std::shared_ptr<media_query_list>& media, const int sheet)
	{
		if (sheet >= 0) m_parsing_sheet = sheet;
		std::string text = str;

		// remove comments
		auto c_start = text.find("/*");

		while (c_start != std::string::npos)
		{
			const auto c_end = text.find("*/", c_start + 2);
			text.erase(c_start, c_end - c_start + 2);
			c_start = text.find("/*");
		}

		auto pos = text.find_first_not_of(" \n\r\t");

		while (pos != std::string::npos)
		{
			while (pos != std::string::npos && text[pos] == '@')
			{
				const auto sPos = pos;
				pos = text.find_first_of('{', pos);

				if (pos != std::string::npos && text[pos] == '{')
				{
					pos = find_close_bracket(text, pos, '{', '}');
				}
				if (pos != std::string::npos)
				{
					parse_atrule(text.substr(sPos, pos - sPos + 1), baseurl, doc, media);
				}
				else
				{
					parse_atrule(text.substr(sPos), baseurl, doc, media);
				}

				if (pos != std::string::npos)
				{
					pos = text.find_first_not_of(" \n\r\t", pos + 1);
				}
			}

			if (pos == std::string::npos)
			{
				break;
			}

			const auto style_start = text.find_first_of('{', pos);
			const auto style_end = text.find_first_of('}', pos);

			if (style_start != std::string::npos && style_end != std::string::npos)
			{
				auto selectors = text.substr(pos, style_start - pos);
				auto styles = text.substr(style_start + 1, style_end - style_start - 1);

				auto st = std::make_shared<style>();
				st->add(styles, baseurl);

				parse_selectors(selectors, st, media);

				if (media)
				{
					doc.add_media_list(media);
				}

				pos = style_end + 1;
			}
			else
			{
				pos = std::string::npos;
			}

			if (pos != std::string::npos)
			{
				pos = text.find_first_not_of(" \n\r\t", pos);
			}
		}
	}

	std::string css::parse_css_url(const std::string& str)
	{
		std::string result;

		const size_t pos1 = str.find_first_of('(');
		const size_t pos2 = str.find_first_of(')');

		if (pos1 != std::string::npos && pos2 != std::string::npos)
		{
			result = str.substr(pos1 + 1, pos2 - pos1 - 1);
			if (result.length())
			{
				if (result[0] == '\'' || result[0] == '"')
				{
					result.erase(0, 1);
				}
			}
			if (result.length())
			{
				if (result[result.length() - 1] == '\'' || result[result.length() - 1] == '"')
				{
					result.erase(result.length() - 1, 1);
				}
			}
		}

		return result;
	}

	void css::parse_selectors(const std::string& text, const std::shared_ptr<style>& styles,
	                          std::shared_ptr<media_query_list>& media)
	{
		const auto tokens = split_string(text, ',');

		for (const auto& tok : tokens)
		{
			auto selector = std::make_shared<css_selector>(styles, media);

			if (selector->parse(tok))
			{
				selector->calc_specificity();
				add_selector(selector);
			}
		}
	}

	void css::sort_selectors()
	{
		sort(m_selectors.begin(), m_selectors.end(), std::less<std::shared_ptr<css_selector>>());
		rebuild_buckets();
	}

	// Classify each selector by the most specific part of its rightmost compound.
	// Priority: id > class > tag > universal. A class-keyed selector may require
	// multiple classes (e.g. ".foo.bar"); we register it in every matching bucket so
	// the element probe finds it on ANY of its required classes, and the existing
	// per-selector match re-checks the rest.
	static selector_key compute_selector_key(const css_selector& sel)
	{
		selector_key key;

		for (const auto& a : sel.m_right.m_attrs)
		{
			if (a.attribute == "id" && a.condition == select_equal)
			{
				key.kind = selector_key::bucket_id;
				key.values = {a.val};
				return key;
			}
		}

		std::vector<std::string> all_classes;
		for (const auto& a : sel.m_right.m_attrs)
		{
			if (a.attribute == "class" && a.condition == select_equal)
			{
				auto tokens = split_string(a.val);
				for (auto& t : tokens)
				{
					trim(t);
					if (!t.empty()) all_classes.push_back(std::move(t));
				}
			}
		}
		if (!all_classes.empty())
		{
			key.kind = selector_key::bucket_class;
			key.values = std::move(all_classes);
			return key;
		}

		if (!sel.m_right.m_tag.empty() && sel.m_right.m_tag != "*")
		{
			key.kind = selector_key::bucket_tag;
			key.values = {sel.m_right.m_tag};
			return key;
		}

		key.kind = selector_key::bucket_universal;
		return key;
	}

	// What an ancestor of any element the selector matches must carry: the id, classes and tag of each compound
	// that lies beyond a descendant or child combinator. Compounds joined to the subject only by sibling
	// combinators are siblings, not ancestors, and add nothing.
	static std::vector<uint32_t> ancestor_hashes(const css_selector& sel)
	{
		std::vector<uint32_t> hashes;
		bool ancestor = false;
		for (const css_selector* s = &sel; s->m_left && hashes.size() < 8; s = s->m_left.get())
		{
			if (s->m_combinator == combinator_descendant || s->m_combinator == combinator_child) ancestor = true;
			if (!ancestor) continue;

			const auto& compound = s->m_left->m_right;
			if (!compound.m_tag.empty() && compound.m_tag != "*")
				hashes.push_back(ancestor_filter::hash('t', compound.m_tag));
			for (const auto& a : compound.m_attrs)
			{
				if (a.condition != select_equal || (a.attribute != "id" && a.attribute != "class")) continue;
				for (auto token : split_string(a.val))
				{
					trim(token);
					if (token.empty()) continue;
					for (auto& c : token) c = static_cast<char>(ascii_lower(static_cast<unsigned char>(c)));
					hashes.push_back(ancestor_filter::hash(a.attribute == "id" ? '#' : '.', token));
				}
			}
		}
		return hashes;
	}

	void css::rebuild_buckets()
	{
		m_by_id.clear();
		m_by_class.clear();
		m_by_tag.clear();
		m_universal.clear();

		int rank = 0;
		for (const auto& sel : m_selectors)
		{
			sel->m_rank = rank++;
			sel->m_ancestor_hashes = ancestor_hashes(*sel);
			sel->m_key = compute_selector_key(*sel);
			switch (sel->m_key.kind)
			{
			case selector_key::bucket_id: m_by_id[sel->m_key.values.front()].push_back(sel.get()); break;
			case selector_key::bucket_class:
				for (const auto& c : sel->m_key.values)
				{
					m_by_class[c].push_back(sel.get());
				}
				break;
			case selector_key::bucket_tag: m_by_tag[sel->m_key.values.front()].push_back(sel.get()); break;
			case selector_key::bucket_universal: m_universal.push_back(sel.get()); break;
			}
		}
	}

	namespace
	{
		// Whether this engine reads a declaration: a property it knows, and for display a value it lays out.
		bool supports_declaration(const std::string_view declaration)
		{
			const auto colon = declaration.find(':');
			if (colon == std::string_view::npos) return false;
			const auto name = trim_lower(std::string(declaration.substr(0, colon)));
			const auto value = trim_lower(std::string(declaration.substr(colon + 1)));
			if (name == "display")
				return value_index(value, style_display_strings, -1) >= 0 || value == "grid" ||
				       value == "inline-grid" || value == "contents" || value == "flow-root";
			return style::is_known_property(name);
		}

		bool supports_condition(media_reader& reader);

		bool supports_term(media_reader& reader)
		{
			if (reader.peek() == '(')
			{
				const auto inner = reader.take_group();
				if (!inner)
				{
					reader.failed = true;
					return false;
				}
				const auto content = trim_view(*inner);
				media_reader nested(content);
				const auto first = nested.peek_word();
				if (content.starts_with('(') || first == "not" || first == "selector" || first == "font-tech" ||
				    first == "font-format")
				{
					const bool result = supports_condition(nested);
					if (nested.failed || !nested.at_end()) reader.failed = true;
					return result;
				}
				return supports_declaration(content);
			}

			// selector(), font-tech() and font-format() name features this engine does not test for.
			const auto function = reader.take_word();
			if (function.empty() || !reader.take_group()) reader.failed = true;
			return false;
		}

		// not <term> | <term> [and <term>]* | <term> [or <term>]*
		bool supports_condition(media_reader& reader)
		{
			if (reader.take_word("not")) return !supports_term(reader);

			bool result = supports_term(reader);
			const auto joiner = reader.peek_word();
			if (joiner != "and" && joiner != "or") return result;
			while (reader.take_word(joiner))
			{
				const bool next = supports_term(reader);
				result = joiner == "and" ? result && next : result || next;
			}
			return result;
		}
	}

	// The condition of an @supports rule, as "(display: grid) and (not (mask-image: none))".
	bool css::supports(const std::string& condition)
	{
		const auto text = trim_lower(condition);
		media_reader reader(text);
		const bool result = supports_condition(reader);
		return result && !reader.failed && reader.at_end();
	}

	void css::parse_atrule(const std::string& text, const std::string& baseurl, document& doc,
	                       std::shared_ptr<media_query_list>& media)
	{
		if (text.substr(0, 7) == "@import")
		{
			constexpr int sPos = 7;
			std::string iStr = text.substr(sPos);
			if (iStr[iStr.length() - 1] == ';')
			{
				iStr.erase(iStr.length() - 1);
			}
			trim(iStr);
			auto tokens = split_string(iStr, " ");
			if (!tokens.empty())
			{
				auto url = parse_css_url(tokens.front());

				if (url.empty())
				{
					url = tokens.front();
				}
				tokens.erase(tokens.begin());
				std::string css_baseurl;

				if (!baseurl.empty())
				{
					css_baseurl = baseurl;
				}

				doc.import_css(url, css_baseurl, empty, m_parsing_sheet);

				/*if (!css_text.empty())
				{
				std::shared_ptr<media_query_list> new_media = media;
				if (!tokens.empty())
				{
				std::string media_str;
				for (const auto &tok : tokens)
				{
				if (iter != tokens.begin())
				{
				media_str += " ";
				}
				media_str += (*iter);
				}
				new_media = media_query_list::create_from_string(media_str, doc);
				if (!new_media)
				{
				new_media = media;
				}
				}
				parse_stylesheet(css_text, css_baseurl, doc, new_media);
				}*/
			}
		}
		else if (text.substr(0, 6) == "@media")
		{
			const auto b1 = text.find_first_of('{');
			const auto b2 = text.find_last_of('}');

			if (b1 != std::string::npos)
			{
				std::string media_type = text.substr(6, b1 - 6);
				trim(media_type);
				// A rule nested in another @media applies where both match.
				std::shared_ptr<media_query_list> new_media = media_query_list::create_from_string(media_type, media);

				std::string media_style;
				if (b2 != std::string::npos)
				{
					media_style = text.substr(b1 + 1, b2 - b1 - 1);
				}
				else
				{
					media_style = text.substr(b1 + 1);
				}

				parse_stylesheet(media_style, baseurl, doc, new_media);
			}
		}
		else if (text.substr(0, 9) == "@supports")
		{
			// Only the rules of a condition this engine meets apply: Wikipedia's icons are masks where masks are
			// supported and background images where they are not.
			const auto b1 = text.find_first_of('{');
			const auto b2 = text.find_last_of('}');

			if (b1 != std::string::npos && supports(text.substr(9, b1 - 9)))
			{
				std::string supports_style;
				if (b2 != std::string::npos)
				{
					supports_style = text.substr(b1 + 1, b2 - b1 - 1);
				}
				else
				{
					supports_style = text.substr(b1 + 1);
				}

				parse_stylesheet(supports_style, baseurl, doc, media);
			}
		}
	}

	static size get_img_size(const image_ptr& img)
	{
		return img ? img->dimensions() : size{};
	}

	static void draw_img(device_context& dc, const image_ptr& img, const position& pos)
	{
		if (img && pos.width > 0 && pos.height > 0)
		{
			dc.draw_image(img, pos);
		}
	}

	static void draw_img_bg(device_context& dc, const image_ptr& bgimg, const position& draw_pos, const position& pos,
	                        const background_repeat repeat, background_attachment /*attachment*/)
	{
		if (!bgimg) return;

		const auto dim = bgimg->dimensions();
		const int img_width = dim.width;
		const int img_height = dim.height;

		if (img_width <= 0 || img_height <= 0) return;

		dc.push_clip(draw_pos);

		const auto blit = [&](const int x, const int y)
		{
			dc.draw_image(bgimg, position(x, y, img_width, img_height));
		};

		switch (repeat)
		{
		case background_repeat_no_repeat: blit(pos.x, pos.y); break;
		case background_repeat_repeat_x:
			for (int x = pos.left(); x < pos.right(); x += img_width) blit(x, pos.top());
			for (int x = pos.left() - img_width; x + img_width > draw_pos.left(); x -= img_width) blit(x, pos.top());
			break;
		case background_repeat_repeat_y:
			for (int y = pos.top(); y < pos.bottom(); y += img_height) blit(pos.left(), y);
			for (int y = pos.top() - img_height; y + img_height > draw_pos.top(); y -= img_height) blit(pos.left(), y);
			break;
		case background_repeat_repeat:
			for (int x = pos.left(); x < pos.right(); x += img_width)
				for (int y = pos.top(); y < pos.bottom(); y += img_height) blit(x, y);
			break;
		}

		dc.pop_clip();
	}

	void renderer::draw_text(const std::string_view text, const font_handle hFont, const web_color& color,
	                         const position& pos)
	{
		apply_clip();
		_ctx->draw_text(pos.left(), pos.top(), text, hFont, color);
		release_clip();
	}

	void renderer::fill_rect(const position& pos, const web_color& color, const css_border_radius& radius)
	{
		apply_clip();
		fill_rect(pos.x, pos.y, pos.width, pos.height, color, radius);
		release_clip();
	}

	void renderer::draw_list_marker(const list_marker& marker)
	{
		apply_clip();

		// The element already sized the marker box to the bullet; insetting it
		// again shrank a 16px font's disc to a 2px dot.
		const int draw_x = marker.pos.x;
		const int draw_y = marker.pos.y;
		const int draw_width = marker.pos.width;
		const int draw_height = marker.pos.height;

		switch (marker.marker_type)
		{
		case list_style_type_circle:
		{
			draw_ellipse(draw_x, draw_y, draw_width, draw_height, marker.color, 1);
		}
		break;
		case list_style_type_disc:
		{
			fill_ellipse(draw_x, draw_y, draw_width, draw_height, marker.color);
		}
		break;
		case list_style_type_square:
		{
			fill_rect(draw_x, draw_y, draw_width, draw_height, marker.color, css_border_radius());
		}
		break;
		default:
			if (!marker.text.empty())
			{
				_ctx->draw_text(draw_x, draw_y, marker.text, marker.font, marker.color);
			}
			break;
		}
		release_clip();
	}

	void renderer::draw_image(const image_ptr& img, const position& pos)
	{
		draw_img(*_ctx, img, pos);
	}

	size image_size(const image_ptr& img)
	{
		return get_img_size(img);
	}

	void renderer::draw_background(renderer& /*renderer*/, const background_paint& bg)
	{
		apply_clip();

		if (bg.color.alpha > 0)
		{
			fill_rect(bg.border_box, bg.color, bg.border_radius);
		}

		const auto img = bg.image;

		if (img)
		{
			const position pos(bg.position_x, bg.position_y, bg.image_size.width, bg.image_size.height);
			const auto draw_pos = pos;
			draw_img_bg(*_ctx, img, draw_pos, pos, bg.repeat, bg.attachment);
		}

		release_clip();
	}

	void renderer::set_clip(const position& pos, const bool valid_x, const bool valid_y)
	{
		position clip_pos = pos;

		if (!valid_x)
		{
			clip_pos.x = _client_pos.x;
			clip_pos.width = _client_pos.width;
		}
		if (!valid_y)
		{
			clip_pos.y = _client_pos.y;
			clip_pos.height = _client_pos.height;
		}
		m_clips.push_back(clip_pos);
	}

	void renderer::del_clip()
	{
		if (!m_clips.empty())
		{
			m_clips.pop_back();
		}
	}

	void renderer::apply_clip()
	{
		if (!m_clips.empty())
		{
			_ctx->push_clip(m_clips.back());
			++_clip_depth;
		}
	}

	void renderer::release_clip()
	{
		if (_clip_depth > 0)
		{
			_ctx->pop_clip();
			--_clip_depth;
		}
	}

	void renderer::draw_ellipse(const int x, const int y, const int width, const int height, const web_color& color,
	                            const int line_width)
	{
		_ctx->draw_ellipse(position(x, y, width, height), color, line_width > 0 ? line_width : 1);
	}

	void renderer::fill_ellipse(const int x, const int y, const int width, const int height, const web_color& color)
	{
		_ctx->fill_ellipse(position(x, y, width, height), color);
	}

	void renderer::fill_rect(const int x, const int y, const int width, const int height, const web_color& color,
	                         const css_border_radius& /*radius*/)
	{
		// Corners are cascaded and measured but not yet painted rounded.
		_ctx->fill_rect(position(x, y, width, height), color);
	}

	void renderer::draw_borders(const css_borders& borders, const position& draw_pos, bool /*root*/)
	{
		apply_clip();

		if (borders.left.width.val() != 0 && borders.left.style > border_style_hidden)
		{
			const int w = round_f(borders.left.width.val());
			_ctx->fill_rect(position(draw_pos.left(), draw_pos.top(), w, draw_pos.height), borders.left.color);
		}
		if (borders.right.width.val() != 0 && borders.right.style > border_style_hidden)
		{
			const int w = round_f(borders.right.width.val());
			_ctx->fill_rect(position(draw_pos.right() - w, draw_pos.top(), w, draw_pos.height), borders.right.color);
		}
		if (borders.top.width.val() != 0 && borders.top.style > border_style_hidden)
		{
			const int h = round_f(borders.top.width.val());
			_ctx->fill_rect(position(draw_pos.left(), draw_pos.top(), draw_pos.width, h), borders.top.color);
		}
		if (borders.bottom.width.val() != 0 && borders.bottom.style > border_style_hidden)
		{
			const int h = round_f(borders.bottom.width.val());
			_ctx->fill_rect(position(draw_pos.left(), draw_pos.bottom() - h, draw_pos.width, h), borders.bottom.color);
		}

		release_clip();
	}

} // namespace webvis
