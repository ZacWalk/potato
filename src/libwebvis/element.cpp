// element.cpp - The DOM element: its lifecycle, attributes and presentational hints, the cascade into it,
// selector matching, generated content and pointer events. Layout is the box tree's: layout_box.cpp.

#include "pch.h"
#include "element.h"
#include "layout_box.h"
#include "document.h"

namespace webvis
{

	element::element(document& doc, const enum element_type t, std::string text) :
		m_type(t), m_doc(doc), m_text(std::move(text))
	{
		m_parent = nullptr;
		m_skip = false;
		m_loaded = false;

		if (m_type == el_before)
		{
			set_tag_name("::before");
		}
		else if (m_type == el_after)
		{
			set_tag_name("::after");
		}
		else if (m_type == el_cdata || m_type == el_comment)
		{
			m_skip = true;
		}
	}

	element::~element()
	{
		// A box outlives its element only until the next box tree; it paints as it was, and events pass it by.
		if (m_layout)
		{
			m_layout->m_element = nullptr;
			m_layout->m_text = {};
		}
	}

	bool element::is_white_space() const
	{
		if (m_type != el_space) return false;
		const auto ws = get_white_space();
		return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
	}

	bool element::is_ancestor(const element* el)
	{
		auto el_parent = parent();

		while (el_parent)
		{
			if (el_parent == el) return true;
			el_parent = el_parent->parent();
		}
		return false;
	}

	bool element::append_space(const std::string_view val)
	{
		if (m_type == el_style || m_type == el_script || m_type == el_svg)
		{
			m_text += val;
		}
		else
		{
			append_child(std::make_unique<element>(m_doc, el_space, std::string(val)));
		}

		return true;
	}

	bool element::append_text(const std::string_view val)
	{
		if (m_type == el_style || m_type == el_script || m_type == el_svg)
		{
			m_text += val;
		}
		else
		{
			append_child(std::make_unique<element>(m_doc, el_text, std::string(val)));
		}

		return true;
	}

	std::unique_ptr<element> element::append_child(std::unique_ptr<element> el)
	{
		assert(el);

		if (!el) return {};

		// SVG elements skip all child elements
		if (m_type == el_svg)
		{
			return el;
		}

		if (m_type == el_table)
		{
			const auto& tag = el->get_tag_name();

			if (tag != "tbody" && tag != "thead" && tag != "tfoot" && tag != "tr" && tag != "caption" &&
			    tag != "colgroup")
			{
				return el;
			}
		}

		el->parent(this);
		m_children.push_back(std::move(el));
		return {};
	}

	void element::set_attr(const std::string_view k, const std::string_view val)
	{
		if (!k.empty())
		{
			m_attrs[std::string(k)] = val;

			// Selector bucketing reads these in apply_stylesheet, which runs before
			// parse_styles, so they must be live as soon as the parser sets them.
			if (is_equal(k, "id")) m_id = val;
			else if (is_equal(k, "class")) m_class = val;
			else if (is_equal(k, "style"))
			{
				// Parsed once: every cascade merges the same declarations last.
				m_inline_style = std::make_unique<style>();
				m_inline_style->add(std::string(val), "");
			}
		}
	}

	std::string_view element::get_attr(const std::string_view name, const std::string_view def) const
	{
		const auto attr = m_attrs.find(name);

		if (attr != m_attrs.end())
		{
			return attr->second;
		}
		return def;
	}

	// True when every whitespace-delimited token of `needles` also appears in
	// `haystack`. Allocation-free; both sides are scanned in place.
	static bool contains_all_tokens(const std::string_view haystack, const std::string_view needles)
	{
		const auto is_space = [](const char c)
		{
			return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
		};

		const auto next_token = [&](std::string_view& s) -> std::string_view
		{
			while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
			size_t n = 0;
			while (n < s.size() && !is_space(s[n])) ++n;
			const auto tok = s.substr(0, n);
			s.remove_prefix(n);
			return tok;
		};

		auto rest = needles;

		while (true)
		{
			const auto needle = next_token(rest);
			if (needle.empty()) break;

			auto scan = haystack;
			auto found = false;

			while (!found)
			{
				const auto tok = next_token(scan);
				if (tok.empty()) break;
				found = is_equal(tok, needle);
			}

			if (!found) return false;
		}

		return true;
	}

	void element::apply_stylesheet(const css& styles)
	{
		ancestor_filter ancestors;
		apply_stylesheet(styles, ancestors);
	}

	void element::apply_stylesheet(const css& styles, ancestor_filter& ancestors)
	{
		if (m_type == el_before || m_type == el_after || m_type == el_text || m_type == el_space ||
		    m_type == el_style || m_type == el_script || m_type == el_svg)
		{
			return;
		}

		if (m_type == el_anchor)
		{
			if (!get_attr("href").empty() && std::ranges::find(m_pseudo_classes, "link") == m_pseudo_classes.end())
			{
				m_pseudo_classes.push_back("link");
			}
		}

		remove_before_after();
		m_used_styles.clear();

		// This element's features, lowercase as the selectors are: they choose the buckets to probe here and go
		// into the ancestor filter for the children.
		std::string id_lower = m_id;
		for (auto& ch : id_lower) ch = static_cast<char>(ascii_lower(static_cast<unsigned char>(ch)));
		std::vector<std::string> classes;
		if (!m_class.empty())
		{
			classes = split_string(m_class);
			std::erase_if(classes, [](std::string& c)
			{
				trim(c);
				for (auto& ch : c) ch = static_cast<char>(ascii_lower(static_cast<unsigned char>(ch)));
				return c.empty();
			});
		}

		// Build a small candidate list from the buckets that could possibly match this
		// element's rightmost compound, instead of scanning every selector in the sheet.
		// Typically 10-100x fewer candidates on real pages (e.g. Wikipedia).
		using selector_list = std::vector<const css_selector*>;
		const selector_list* probe_lists[32];
		size_t probe_count = 0;

		const auto add_list = [&](const selector_list* list)
		{
			if (list && !list->empty() && probe_count < std::size(probe_lists))
			{
				probe_lists[probe_count++] = list;
			}
		};

		const auto& universal = styles.universal_selectors();
		if (!universal.empty()) probe_lists[probe_count++] = &universal;
		if (!m_tag.empty()) add_list(styles.selectors_by_tag(m_tag)); // m_tag is already lowercased by the parser
		if (!id_lower.empty()) add_list(styles.selectors_by_id(id_lower));
		for (const auto& c : classes) add_list(styles.selectors_by_class(c));

		// A selector keyed by class list {a,b} is registered in both bucket a and bucket b, so the lists are
		// merged by cascade rank, as integers, and duplicates dropped. The buffer is reused: the loop below is
		// done with it before any child needs it.
		thread_local selector_list candidates;
		candidates.clear();
		for (size_t i = 0; i < probe_count; ++i)
		{
			candidates.insert(candidates.end(), probe_lists[i]->begin(), probe_lists[i]->end());
		}
		if (probe_count > 1)
		{
			std::sort(candidates.begin(), candidates.end(),
			          [](const css_selector* a, const css_selector* b) { return a->m_rank < b->m_rank; });
			candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
		}

		for (const auto* sel : candidates)
		{
			if (!sel->is_media_valid())
			{
				continue;
			}

			// The bucket narrows by rightmost key; the selector's tag may still disqualify
			// (e.g. selector "a.foo" is in bucket "foo" but only applies to <a>).
			const auto& sel_tag = sel->m_right.m_tag;
			if (!sel_tag.empty() && sel_tag != "*" && sel_tag != m_tag)
			{
				continue;
			}

			// An ancestor the selector needs that none of this element's ancestors is.
			if (!std::ranges::all_of(sel->m_ancestor_hashes,
			                         [&](const uint32_t h) { return ancestors.may_contain(h); }))
			{
				continue;
			}

			const int apply = select(*sel, false);

			if (apply != select_no_match)
			{
				used_selector us(sel, false);
				us.m_used = apply_selector(*sel, apply);
				m_used_styles.push_back(us);
			}
		}
		generate_pseudo_content();

		if (m_children.empty()) return;

		std::vector<uint32_t> features;
		features.reserve(2 + classes.size());
		if (!m_tag.empty()) features.push_back(ancestor_filter::hash('t', m_tag));
		if (!id_lower.empty()) features.push_back(ancestor_filter::hash('#', id_lower));
		for (const auto& c : classes) features.push_back(ancestor_filter::hash('.', c));
		for (const auto h : features) ancestors.add(h);

		for (const auto& child : m_children)
		{
			child->apply_stylesheet(styles, ancestors);
		}

		for (const auto h : features) ancestors.remove(h);
	}

	std::string element::get_style_property(const prop_id name, const bool inherited, const std::string_view def) const
	{
		if (m_type == el_text || m_type == el_space)
		{
			if (inherited)
			{
				return m_parent->get_style_property(name, inherited, def);
			}
			return std::string(def);
		}
		auto found = m_declared.get(name);
		auto pass_parent = false;
		auto explicit_inherit = false;

		if (m_parent)
		{
			if (!found.empty() && is_equal(found, "inherit"))
			{
				pass_parent = true;
				explicit_inherit = true;
			}
			else if (found.empty() && inherited)
			{
				pass_parent = true;
			}
		}

		if (pass_parent)
		{
			const auto parent_ret = m_parent->get_style_property(name, inherited || explicit_inherit, def);

			if (!parent_ret.empty())
			{
				return parent_ret;
			}
		}

		if (found.empty()) found = def;

		return substitute_vars(found);
	}

	std::string element::substitute_vars(const std::string_view value) const
	{
		return substitute_var_references(value, [&](const std::string& name) { return resolve_custom_property(name); });
	}

	void element::parse_styles()
	{
		if (is_text_node()) return;

		m_id = get_attr("id");
		m_class = get_attr("class");

		if (m_inline_style)
		{
			m_declared.add(*m_inline_style);
		}

		compute_style();
		const auto& cs = computed();

		if (cs.display == display_list_item && !cs.inherited.list_style_image.empty())
		{
			m_doc.load_image(css::parse_css_url(cs.inherited.list_style_image), cs.inherited.list_style_image_baseurl);
		}
		if (!cs.bg.m_image.empty())
		{
			m_doc.load_image(cs.bg.m_image, cs.bg.m_baseurl.empty() ? "" : cs.bg.m_baseurl);
		}

		for (const auto& child : m_children)
		{
			child->parse_styles();
		}

		if (m_type == el_image && !m_src.empty() && !m_loaded)
		{
			m_loaded = true;
			m_doc.load_image(m_src, empty);
		}
	}

	int element::select(const css_selector& selector, const bool apply_pseudo)
	{
		if (m_type == el_text || m_type == el_space)
		{
			return select_no_match;
		}

		int right_res = select(selector.m_right, apply_pseudo);

		if (right_res == select_no_match)
		{
			return select_no_match;
		}

		if (selector.m_left)
		{
			if (!m_parent)
			{
				return select_no_match;
			}

			switch (selector.m_combinator)
			{
			case combinator_descendant:
			{
				bool is_pseudo = false;
				const auto res = find_ancestor(*selector.m_left, apply_pseudo, &is_pseudo);

				if (!res)
				{
					return select_no_match;
				}
				if (is_pseudo)
				{
					right_res |= select_match_pseudo_class;
				}
			}
			break;

			case combinator_child:
			{
				const int res = m_parent->select(*selector.m_left, apply_pseudo);
				if (res == select_no_match)
				{
					return select_no_match;
				}
				if (right_res != select_match_pseudo_class)
				{
					right_res |= res;
				}
			}
			break;

			case combinator_adjacent_sibling:
			{
				bool is_pseudo = false;
				const auto res = m_parent->find_adjacent_sibling(this, *selector.m_left, apply_pseudo, &is_pseudo);

				if (!res)
				{
					return select_no_match;
				}
				if (is_pseudo)
				{
					right_res |= select_match_pseudo_class;
				}
			}
			break;

			case combinator_general_sibling:
			{
				bool is_pseudo = false;
				const auto res = m_parent->find_sibling(this, *selector.m_left, apply_pseudo, &is_pseudo);
				if (!res)
				{
					return select_no_match;
				}
				if (is_pseudo)
				{
					right_res |= select_match_pseudo_class;
				}
			}
			break;

			default: right_res = select_no_match;
			}
		}

		return right_res;
	}

	int element::select(const css_element_selector& selector, const bool apply_pseudo)
	{
		if (m_type == el_text || m_type == el_space)
		{
			return select_no_match;
		}

		if (!selector.m_tag.empty() && selector.m_tag != "*")
		{
			if (m_tag != selector.m_tag)
			{
				return select_no_match;
			}
		}

		int res = select_match;

		for (const auto& sa : selector.m_attrs)
		{
			// Pseudo cases never read an attribute; keep the map probe out of their way.
			const auto attr_value = (sa.condition == select_pseudo_element || sa.condition == select_pseudo_class)
			                            ? std::string_view()
			                            : get_attr(sa.attribute);

			switch (sa.condition)
			{
			case select_exists:
				if (!m_attrs.contains(sa.attribute))
				{
					return select_no_match;
				}
				break;
			case select_equal:
			{
				if (attr_value.empty())
				{
					return select_no_match;
				}
				if (sa.attribute == "class")
				{
					// Every whitespace-delimited token of the selector must appear
					// in the element's class list. Walked in place -- this runs for
					// every candidate selector on every element, so the old
					// split_string pair was the single hottest allocation in the cascade.
					if (!contains_all_tokens(attr_value, sa.val))
					{
						return select_no_match;
					}
				}
				else
				{
					if (!is_equal(sa.val, attr_value))
					{
						return select_no_match;
					}
				}
			}
			break;
			case select_contain_str:
			{
				if (attr_value.empty())
				{
					return select_no_match;
				}
				if (attr_value.find(sa.val) == std::string_view::npos)
				{
					return select_no_match;
				}
			}
			break;
			case select_contain_word:
				if (attr_value.empty() || !contains_all_tokens(attr_value, sa.val))
				{
					return select_no_match;
				}
				break;
			case select_dash_match:
				if (!is_equal(attr_value, sa.val) &&
				    !(attr_value.size() > sa.val.size() && attr_value[sa.val.size()] == '-' &&
				      nicmp(attr_value.data(), sa.val.c_str(), sa.val.size()) == 0))
				{
					return select_no_match;
				}
				break;
			case select_start_str:
			{
				if (attr_value.empty())
				{
					return select_no_match;
				}
				if (attr_value.length() < sa.val.length() || nicmp(attr_value.data(), sa.val.c_str(), sa.val.length()))
				{
					return select_no_match;
				}
			}
			break;
			case select_end_str:
			{
				if (attr_value.empty())
				{
					return select_no_match;
				}
				if (attr_value.length() < sa.val.length())
				{
					return select_no_match;
				}
				const auto offset = attr_value.length() - sa.val.length();
				if (nicmp(attr_value.data() + offset, sa.val.c_str(), sa.val.length()) != 0)
				{
					return select_no_match;
				}
			}
			break;
			case select_pseudo_element:
				if (sa.val == "after")
				{
					res |= select_match_with_after;
				}
				else if (sa.val == "before")
				{
					res |= select_match_with_before;
				}
				else
				{
					return select_no_match;
				}
				break;
			case select_pseudo_class:
				if (apply_pseudo)
				{
					if (!m_parent) return select_no_match;

					const int pseudo = sa.pseudo;

					switch (pseudo)
					{
					case pseudo_class_only_child:
						if (!m_parent->is_only_child(this, false))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_only_of_type:
						if (!m_parent->is_only_child(this, true))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_first_child:
						if (!m_parent->is_nth_child(this, 0, 1, false))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_first_of_type:
						if (!m_parent->is_nth_child(this, 0, 1, true))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_last_child:
						if (!m_parent->is_nth_last_child(this, 0, 1, false))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_last_of_type:
						if (!m_parent->is_nth_last_child(this, 0, 1, true))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_nth_child:
					case pseudo_class_nth_of_type:
					case pseudo_class_nth_last_child:
					case pseudo_class_nth_last_of_type:
					{
						const int num = sa.nth_a;
						const int off = sa.nth_b;
						if (!num && !off) return select_no_match;
						switch (pseudo)
						{
						case pseudo_class_nth_child:
							if (!m_parent->is_nth_child(this, num, off, false))
							{
								return select_no_match;
							}
							break;
						case pseudo_class_nth_of_type:
							if (!m_parent->is_nth_child(this, num, off, true))
							{
								return select_no_match;
							}
							break;
						case pseudo_class_nth_last_child:
							if (!m_parent->is_nth_last_child(this, num, off, false))
							{
								return select_no_match;
							}
							break;
						case pseudo_class_nth_last_of_type:
							if (!m_parent->is_nth_last_child(this, num, off, true))
							{
								return select_no_match;
							}
							break;
						}
					}
					break;
					case pseudo_class_not:
						if (sa.negated && select(*sa.negated, apply_pseudo))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_is:
					case pseudo_class_where:
						if (std::ranges::none_of(sa.any_of, [&](const auto& compound)
						{ return select(*compound, apply_pseudo) != select_no_match; }))
						{
							return select_no_match;
						}
						break;
					case pseudo_class_root:
						if (m_parent != nullptr && m_parent->m_parent != nullptr)
						{
							return select_no_match;
						}
						break;
					default:
						if (std::find(m_pseudo_classes.begin(), m_pseudo_classes.end(), sa.val) ==
						    m_pseudo_classes.end())
						{
							return select_no_match;
						}
						break;
					}
				}
				else
				{
					res |= select_match_pseudo_class;
				}
				break;
			}
		}
		return res;
	}

	element* element::find_ancestor(const css_selector& selector, const bool apply_pseudo, bool* is_pseudo)
	{
		if (!m_parent)
		{
			return nullptr;
		}
		const int res = m_parent->select(selector, apply_pseudo);
		if (res != select_no_match)
		{
			if (is_pseudo)
			{
				*is_pseudo = (res & select_match_pseudo_class) != 0;
			}
			return m_parent;
		}
		return m_parent->find_ancestor(selector, apply_pseudo, is_pseudo);
	}

	void element::parse_attributes()
	{
		// Every cascade starts from nothing: the hints, then the matched rules, then the style attribute.
		// Without this, a declaration whose rule stopped applying - a media query that no longer matches - stayed.
		m_declared.clear();
		m_hints.reset();
		add_presentational_hints();
		if (m_hints) m_declared.add(*m_hints);

		if (m_type == el_title)
		{
			m_doc.set_caption(get_text());
		}
		else if (m_type == el_style)
		{
			if (!m_loaded)
			{
				m_loaded = true;
				m_doc.add_stylesheet(m_text, "", std::string(get_attr("media", "")), m_doc.next_sheet());
			}
		}
		else if (m_type == el_link)
		{
			if (!m_loaded)
			{
				m_loaded = true;

				const auto rel = get_attr("rel");

				if (!rel.empty() && rel == "stylesheet")
				{
					const std::string media(get_attr("media"));
					const std::string href(get_attr("href"));

					if (!href.empty())
					{
						m_doc.import_css(href, empty, media, m_doc.next_sheet());
					}
				}
				else
				{
					m_doc.link(this);
				}
			}
		}
		else if (m_type == el_base)
		{
			m_doc.set_base_url(std::string(get_attr("href")));
		}

		for (const auto& child : m_children)
		{
			child->parse_attributes();
		}
	}

	// HTML's presentational attributes, as declarations below every CSS rule.
	void element::add_presentational_hints()
	{
		// Legacy presentational colour, still common on table layouts such as
		// Hacker News. Like the other hints here it sits below every CSS rule.
		if (m_type == el_tr || m_type == el_td || m_type == el_table || m_type == el_body)
		{
			std::string bgcolor(get_attr("bgcolor"));

			if (!bgcolor.empty())
			{
				if ((bgcolor.size() == 3 || bgcolor.size() == 6) &&
				    std::all_of(bgcolor.begin(), bgcolor.end(),
				                [](const char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }))
				{
					bgcolor.insert(0, "#");
				}

				hints().add_property("background-color", bgcolor, "", false);
			}
		}

		if (m_type == el_tr)
		{
			std::string str(get_attr("align"));

			if (!str.empty())
			{
				hints().add_property("text-align", str, "", false);
			}

			str = get_attr("valign");

			if (!str.empty())
			{
				hints().add_property("vertical-align", str, "", false);
			}
		}
		else if (m_type == el_td)
		{
			std::string str(get_attr("width"));

			if (!str.empty())
			{
				hints().add_property("width", str, "", false);
			}

			str = get_attr("background");

			if (!str.empty())
			{
				std::string url = "url('";
				url += str;
				url += "')";
				hints().add_property("background-image", url, "", false);
			}

			str = get_attr("align");

			if (!str.empty())
			{
				hints().add_property("text-align", str, "", false);
			}

			str = get_attr("valign");

			if (!str.empty())
			{
				hints().add_property("vertical-align", str, "", false);
			}
		}
		else if (m_type == el_table)
		{
			std::string str(get_attr("width"));

			if (!str.empty())
			{
				hints().add_property("width", str, "", false);
			}

			str = get_attr("align");

			if (!str.empty())
			{
				int align = value_index(str, "left;center;right");

				switch (align)
				{
				case 1:
					hints().add_property("margin-left", "auto", "", false);
					hints().add_property("margin-right", "auto", "", false);
					break;
				case 2:
					hints().add_property("margin-left", "auto", "", false);
					hints().add_property("margin-right", "0", "", false);
					break;
				}
			}

			str = get_attr("cellspacing");

			if (!str.empty())
			{
				std::string val = str;
				val += " ";
				val += str;
				hints().add_property("border-spacing", val, "", false);
			}

			str = get_attr("border");

			if (!str.empty())
			{
				hints().add_property("border-width", str, "", false);
			}
		}
		else if (m_type == el_para)
		{
			const std::string str(get_attr("align"));

			if (!str.empty())
			{
				hints().add_property("text-align", str, "", false);
			}
		}
		if (m_type == el_image)
		{
			m_src = get_attr(m_tag == "video" ? "poster" : "src");

			const std::string attr_height(get_attr("height"));

			if (!attr_height.empty())
			{
				hints().add_property("height", attr_height, empty, false);
			}

			const std::string attr_width(get_attr("width"));

			if (!attr_width.empty())
			{
				hints().add_property("width", attr_width, empty, false);
			}
		}
		else if (m_type == el_svg)
		{
			std::string str(get_attr("width"));
			if (!str.empty())
			{
				hints().add_property("width", str, empty, false);
			}
			else
			{
				hints().add_property("width", "24px", empty, false);
			}

			str = get_attr("height");
			if (!str.empty())
			{
				hints().add_property("height", str, empty, false);
			}
			else
			{
				hints().add_property("height", "24px", empty, false);
			}
		}
		else if (m_type == el_font)
		{
			std::string str(get_attr("color"));

			if (!str.empty())
			{
				hints().add_property("color", str, empty, false);
			}

			str = get_attr("face");

			if (!str.empty())
			{
				hints().add_property("font-family", str, empty, false);
			}

			str = get_attr("size");

			if (!str.empty())
			{
				int sz = safe_stoi(str);
				if (sz <= 1)
				{
					hints().add_property("font-size", "x-small", empty, false);
				}
				else if (sz >= 6)
				{
					hints().add_property("font-size", "xx-large", empty, false);
				}
				else
				{
					switch (sz)
					{
					case 2: hints().add_property("font-size", "small", empty, false); break;
					case 3: hints().add_property("font-size", "medium", empty, false); break;
					case 4: hints().add_property("font-size", "large", empty, false); break;
					case 5: hints().add_property("font-size", "x-large", empty, false); break;
					}
				}
			}
		}
		else if (m_type == el_div)
		{
			const std::string str(get_attr("align"));

			if (!str.empty())
			{
				hints().add_property("text-align", str, empty, false);
			}
		}
		else if (m_type == el_break)
		{
			const std::string attr_clear(get_attr("clear"));

			if (!attr_clear.empty())
			{
				hints().add_property("clear", attr_clear, empty, false);
			}
		}
	}

	std::string element::get_text() const
	{
		if (m_type == el_cdata || m_type == el_comment || m_type == el_text || m_type == el_style || m_type == el_space)
		{
			return m_text;
		}

		std::string result;

		for (const auto& child : m_children)
		{
			result += child->get_text();
		}

		return result;
	}

	void element::set_data(const std::string_view data)
	{
		// Raw-text elements (<style>, <script>, <svg>) deliver their content as a
		// single data token rather than as words, so they must accumulate it too.
		if (m_type == el_cdata || m_type == el_comment || m_type == el_style || m_type == el_script || m_type == el_svg)
		{
			m_text += data;
		}
	}

	bool element::on_mouse_over()
	{
		bool ret = false;
		auto el = this;

		while (el)
		{
			if (el->set_pseudo_class("hover", true))
			{
				ret = true;
			}
			el = el->parent();
		}

		return ret;
	}

	bool element::find_styles_changes(position::vector& redraw_boxes)
	{
		if (is_text_node())
		{
			return false;
		}

		bool ret = false;
		bool apply = false;
		for (auto iter = m_used_styles.begin(); iter != m_used_styles.end() && !apply; ++iter)
		{
			if (iter->m_selector->is_media_valid())
			{
				const int res = select(*iter->m_selector, true);
				if ((res == select_no_match && iter->m_used) || (res == select_match && !iter->m_used))
				{
					apply = true;
				}
			}
		}

		if (apply)
		{
			if (m_layout) m_layout->get_redraw_boxes(redraw_boxes);

			ret = true;
			refresh_styles();
			parse_styles();
			m_doc.restyled(*this);
		}
		for (const auto& child : m_children)
		{
			if (!child->skip() && child->find_styles_changes(redraw_boxes))
			{
				ret = true;
			}
		}
		return ret;
	}

	bool element::on_mouse_leave()
	{
		bool ret = false;
		auto el = this;

		while (el)
		{
			if (el->set_pseudo_class("hover", false))
			{
				ret = true;
			}
			if (el->set_pseudo_class("active", false))
			{
				ret = true;
			}
			el = el->parent();
		}

		return ret;
	}

	bool element::on_lbutton_down()
	{
		return set_pseudo_class("active", true);
	}

	bool element::on_lbutton_up()
	{
		bool ret = false;

		if (set_pseudo_class("active", false))
		{
			ret = true;
			on_click();
		}

		return ret;
	}

	void element::on_click()
	{
		if (m_type == el_anchor)
		{
			const std::string href(get_attr("href"));

			if (!href.empty())
			{
				m_doc.on_anchor_click(href, this);
			}
		}
		else if (parent())
		{
			parent()->on_click();
		}
	}

	std::string element::get_cursor() const
	{
		return inherited().cursor;
	}

	void element::set_tag_name(const std::string_view name)
	{
		m_tag = name;
	}

	bool element::set_pseudo_class(const std::string& pclass, const bool add)
	{
		bool ret = false;
		if (add)
		{
			if (std::find(m_pseudo_classes.begin(), m_pseudo_classes.end(), pclass) == m_pseudo_classes.end())
			{
				m_pseudo_classes.push_back(pclass);
				ret = true;
			}
		}
		else
		{
			const auto pi = std::find(m_pseudo_classes.begin(), m_pseudo_classes.end(), pclass);
			if (pi != m_pseudo_classes.end())
			{
				m_pseudo_classes.erase(pi);
				ret = true;
			}
		}
		return ret;
	}

	// The number an ordered list gives this item: the list's start, or one, counted on through the items before
	// it, or its own value attribute.
	int element::list_item_ordinal() const
	{
		if (!m_parent) return 1;

		const bool reversed = m_parent->m_attrs.contains("reversed");
		const int step = reversed ? -1 : 1;
		const auto start = m_parent->get_attr("start");
		int n = 1;
		if (!start.empty())
		{
			n = safe_stoi(std::string(start), 1);
		}
		else if (reversed)
		{
			n = static_cast<int>(std::ranges::count_if(m_parent->m_children, [](const auto& child)
			{ return child->computed().display == display_list_item; }));
		}

		n -= step;
		for (const auto& sibling : m_parent->m_children)
		{
			if (sibling->computed().display != display_list_item) continue;
			const auto value = sibling->get_attr("value");
			n = value.empty() ? n + step : safe_stoi(std::string(value), n + step);
			if (sibling.get() == this) break;
		}
		return n;
	}

	// The marker a counter style writes before this item, as "3. ", or nothing for a bullet. The scripts this
	// engine does not number in are counted in decimal.
	std::string element::list_marker_text() const
	{
		return list_marker_text(list_item_ordinal());
	}

	std::string element::list_marker_text(const int n) const
	{
		switch (marker_style())
		{
		case list_style_type_none:
		case list_style_type_disc:
		case list_style_type_circle:
		case list_style_type_square: return {};
		default: break;
		}

		const auto alphabetic = [](int value, const std::vector<std::string_view>& digits)
		{
			// Bijective: a, b, ... z, aa, ab ...
			std::string text;
			const int base = static_cast<int>(digits.size());
			while (value > 0)
			{
				--value;
				text.insert(0, digits[static_cast<size_t>(value % base)]);
				value /= base;
			}
			return text;
		};
		const auto latin = [&](const char first)
		{
			std::vector<std::string_view> letters;
			static const std::string lower = "abcdefghijklmnopqrstuvwxyz";
			static const std::string upper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
			const std::string& alphabet = first == 'a' ? lower : upper;
			letters.reserve(alphabet.size());
			for (size_t i = 0; i < alphabet.size(); ++i) letters.emplace_back(alphabet.data() + i, 1);
			return alphabetic(n, letters);
		};
		const auto roman = [&](const bool upper)
		{
			static constexpr std::pair<int, std::string_view> numerals[] = {{1000, "m"}, {900, "cm"}, {500, "d"},
			                                                                {400, "cd"}, {100, "c"},  {90, "xc"},
			                                                                {50, "l"},   {40, "xl"},  {10, "x"},
			                                                                {9, "ix"},   {5, "v"},    {4, "iv"},
			                                                                {1, "i"}};
			std::string text;
			int value = n;
			for (const auto& [weight, numeral] : numerals)
			{
				for (; value >= weight; value -= weight) text += numeral;
			}
			if (upper)
			{
				for (auto& c : text) c = static_cast<char>(c - 'a' + 'A');
			}
			return text;
		};

		std::string text;
		switch (marker_style())
		{
		case list_style_type_decimal_leading_zero: text = (n >= 0 && n < 10 ? "0" : "") + std::to_string(n); break;
		case list_style_type_lower_alpha:
		case list_style_type_lower_latin:
			if (n > 0) text = latin('a');
			break;
		case list_style_type_upper_alpha:
		case list_style_type_upper_latin:
			if (n > 0) text = latin('A');
			break;
		case list_style_type_lower_roman:
			if (n > 0 && n < 4000) text = roman(false);
			break;
		case list_style_type_upper_roman:
			if (n > 0 && n < 4000) text = roman(true);
			break;
		case list_style_type_lower_greek:
			if (n > 0)
			{
				static const std::vector<std::string_view> greek = {"\xCE\xB1", "\xCE\xB2", "\xCE\xB3", "\xCE\xB4",
				                                                    "\xCE\xB5", "\xCE\xB6", "\xCE\xB7", "\xCE\xB8",
				                                                    "\xCE\xB9", "\xCE\xBA", "\xCE\xBB", "\xCE\xBC",
				                                                    "\xCE\xBD", "\xCE\xBE", "\xCE\xBF", "\xCF\x80",
				                                                    "\xCF\x81", "\xCF\x83", "\xCF\x84", "\xCF\x85",
				                                                    "\xCF\x86", "\xCF\x87", "\xCF\x88", "\xCF\x89"};
				text = alphabetic(n, greek);
			}
			break;
		default: break;
		}
		if (text.empty()) text = std::to_string(n);
		return text + ". ";
	}

	bool element::is_nth_child(const element* el, const int num, const int off, const bool of_type)
	{
		int idx = 1;

		for (const auto& child : m_children)
		{
			if (child->get_display() != display_inline_text)
			{
				if (!of_type || (of_type && el->get_tag_name() == child->get_tag_name()))
				{
					if (el == child.get())
					{
						if (num != 0)
						{
							// An+B matches when (idx - B) is a non-negative multiple of A,
							// which for a negative A means counting back from B.
							if ((idx - off) % num == 0 && (idx - off) / num >= 0)
							{
								return true;
							}
						}
						else if (idx == off)
						{
							return true;
						}
						return false;
					}
					idx++;
				}
				if (el == child.get()) break;
			}
		}
		return false;
	}

	bool element::is_nth_last_child(const element* el, const int num, const int off, const bool of_type)
	{
		int idx = 1;
		for (auto child = m_children.rbegin(); child != m_children.rend(); ++child)
		{
			if ((*child)->get_display() != display_inline_text)
			{
				if (!of_type || (of_type && el->get_tag_name() == (*child)->get_tag_name()))
				{
					if (el == child->get())
					{
						if (num != 0)
						{
							if ((idx - off) % num == 0 && (idx - off) / num >= 0)
							{
								return true;
							}
						}
						else if (idx == off)
						{
							return true;
						}
						return false;
					}
					idx++;
				}
				if (el == child->get()) break;
			}
		}
		return false;
	}

	element* element::find_adjacent_sibling(const element* el, const css_selector& selector,
	                                        const bool apply_pseudo /*= true*/, bool* is_pseudo /*= 0*/)
	{
		element* ret = nullptr;

		for (const auto& e : m_children)
		{
			if (e->get_display() != display_inline_text)
			{
				if (e.get() == el)
				{
					if (ret)
					{
						const int res = ret->select(selector, apply_pseudo);
						if (res != select_no_match)
						{
							if (is_pseudo)
							{
								*is_pseudo = (res & select_match_pseudo_class) != 0;
							}
							return ret;
						}
					}
					return nullptr;
				}
				ret = e.get();
			}
		}
		return nullptr;
	}

	element* element::find_sibling(const element* el, const css_selector& selector, const bool apply_pseudo /*= true*/,
	                               bool* is_pseudo /*= 0*/)
	{
		element* ret = nullptr;

		for (const auto& e : m_children)
		{
			if (e->get_display() != display_inline_text)
			{
				if (e.get() == el)
				{
					return ret;
				}
				if (!ret)
				{
					const int res = e->select(selector, apply_pseudo);
					if (res != select_no_match)
					{
						if (is_pseudo)
						{
							*is_pseudo = (res & select_match_pseudo_class) != 0;
						}
						ret = e.get();
					}
				}
			}
		}
		return nullptr;
	}

	bool element::is_only_child(const element* el, const bool of_type)
	{
		int child_count = 0;
		for (const auto& child : m_children)
		{
			if (child->get_display() != display_inline_text)
			{
				if (!of_type || (of_type && el->get_tag_name() == child->get_tag_name()))
				{
					child_count++;
				}
				if (child_count > 1) break;
			}
		}
		if (child_count > 1)
		{
			return false;
		}
		return true;
	}

	void element::remove_before_after()
	{
		if (!m_children.empty())
		{
			if (m_children.front()->get_tag_name() == "::before")
			{
				m_children.erase(m_children.begin());
			}
		}
		if (!m_children.empty())
		{
			if (m_children.back()->get_tag_name() == "::after")
			{
				m_children.erase(m_children.end() - 1);
			}
		}
	}

	element* element::get_element_before()
	{
		if (!m_children.empty())
		{
			if (m_children.front()->get_tag_name() == "::before")
			{
				return m_children.front().get();
			}
		}

		auto el = std::make_unique<element>(m_doc, el_before);
		const auto raw = el.get();
		raw->parent(this);
		m_children.insert(m_children.begin(), std::move(el));
		return raw;
	}

	element* element::get_element_after()
	{
		if (!m_children.empty())
		{
			if (m_children.back()->get_tag_name() == "::after")
			{
				return m_children.back().get();
			}
		}
		auto el = std::make_unique<element>(m_doc, el_after);
		const auto raw = el.get();
		raw->parent(this);
		m_children.push_back(std::move(el));
		return raw;
	}

	void element::add_style(const std::shared_ptr<style>& st)
	{
		if (m_type == el_text || m_type == el_space)
		{
			return;
		}

		m_declared.add(*st);
	}

	void element::refresh_styles()
	{
		remove_before_after();

		for (const auto& child : m_children)
		{
			if (child->get_display() != display_inline_text)
			{
				child->refresh_styles();
			}
		}

		m_declared.clear();
		m_hints.reset();
		add_presentational_hints();
		if (m_hints) m_declared.add(*m_hints);

		for (auto& usel : m_used_styles)
		{
			usel.m_used = false;

			if (usel.m_selector->is_media_valid())
			{
				const int apply = select(*usel.m_selector, false);
				if (apply != select_no_match) usel.m_used = apply_selector(*usel.m_selector, apply);
			}
		}
		generate_pseudo_content();
	}

	bool element::apply_selector(const css_selector& sel, const int apply)
	{
		// A pseudo-class was skipped to find the candidates; it decides now. Whatever else matched, a selector
		// naming ::before styles that box: `th:first-child::before` must not float the cell itself.
		if ((apply & select_match_pseudo_class) && !select(sel, true)) return false;

		if (apply & select_match_with_after)
		{
			get_element_after()->add_style(sel.m_style);
			return false;
		}
		if (apply & select_match_with_before)
		{
			get_element_before()->add_style(sel.m_style);
			return false;
		}
		add_style(sel.m_style);
		return true;
	}

	void element::generate_pseudo_content()
	{
		const auto generated = [](element& pseudo)
		{
			const auto content = trimmed(pseudo.get_style_property(prop_id::content, false));
			if (content.empty() || is_equal(content, "none") || is_equal(content, "normal")) return false;
			pseudo.m_children.clear();
			pseudo.add_content(content);
			return true;
		};
		if (!m_children.empty() && m_children.front()->m_type == el_before && !generated(*m_children.front()))
		{
			m_children.erase(m_children.begin());
		}
		if (!m_children.empty() && m_children.back()->m_type == el_after && !generated(*m_children.back()))
		{
			m_children.pop_back();
		}
	}

	// A ::before or ::after's children from its content: strings, with their CSS escapes, attr(), url() and the
	// quote keywords; counter() is not supported and yields nothing.
	void element::add_content(const std::string_view content)
	{
		size_t i = 0;
		while (i < content.size())
		{
			const char c = content[i];
			if (c == '"' || c == '\'')
			{
				std::string text;
				for (++i; i < content.size() && content[i] != c; ++i)
				{
					if (content[i] != '\\' || i + 1 >= content.size())
					{
						text += content[i];
						continue;
					}
					// Up to six hex digits name a code point, and one space after them ends the escape.
					uint32_t code_point = 0;
					size_t digits = 0;
					while (digits < 6 && i + 1 < content.size() &&
					       std::isxdigit(static_cast<unsigned char>(content[i + 1])))
					{
						const char d = content[++i];
						code_point = code_point * 16 + static_cast<uint32_t>(std::isdigit(static_cast<unsigned char>(d))
						                                                         ? d - '0'
						                                                         : (d | 0x20) - 'a' + 10);
						++digits;
					}
					if (digits == 0)
					{
						const char escaped = content[++i];
						if (escaped != '\n') text += escaped;
					}
					else
					{
						if (i + 1 < content.size() && content[i + 1] == ' ') ++i;
						if (code_point == 0 || code_point > 0x10FFFF) code_point = 0xFFFD;
						char32_to_utf8(std::back_inserter(text), code_point);
					}
				}
				++i;
				add_text(text);
			}
			else if (std::isalpha(static_cast<unsigned char>(c)) || c == '-')
			{
				const size_t start = i;
				while (i < content.size() &&
				       (std::isalnum(static_cast<unsigned char>(content[i])) || content[i] == '-' || content[i] == '_'))
				{
					++i;
				}
				const auto name = trim_lower(std::string(content.substr(start, i - start)));
				if (i < content.size() && content[i] == '(')
				{
					const auto close = content.find(')', i);
					const auto params = content.substr(i + 1, close == std::string_view::npos ? std::string_view::npos
					                                                                          : close - i - 1);
					add_function(name, std::string(params));
					i = close == std::string_view::npos ? content.size() : close + 1;
				}
				else if (name == "open-quote")
				{
					add_text("\xE2\x80\x9C");
				}
				else if (name == "close-quote")
				{
					add_text("\xE2\x80\x9D");
				}
			}
			else if (c == '/')
			{
				// What follows is the content's alternative text, for assistive technology: nothing to draw.
				break;
			}
			else
			{
				++i;
			}
		}
	}

	void element::add_text(const std::string_view txt)
	{
		std::string word;
		for (const char c : txt)
		{
			if (c == ' ' || c == '\t')
			{
				if (!word.empty())
				{
					append_child(std::make_unique<element>(m_doc, el_text, word));
					word.clear();
				}
				append_child(std::make_unique<element>(m_doc, el_space, std::string(1, c)));
			}
			else
			{
				word += c;
			}
		}
		if (!word.empty())
		{
			append_child(std::make_unique<element>(m_doc, el_text, word));
		}
	}

	void element::add_function(const std::string& fnc, const std::string& params)
	{
		const int idx = value_index(fnc, "attr;counter;url");

		switch (idx)
		{
		// attr
		case 0:
		{
			const std::string attr_value(m_parent->get_attr(trim_lower(params)));

			if (!attr_value.empty())
			{
				add_text(attr_value);
			}
		}
		break;
		// counter
		case 1: break;
		// url
		case 2:
		{
			std::string p_url = params;
			trim(p_url);
			if (!p_url.empty())
			{
				if (p_url.at(0) == '\'' || p_url.at(0) == '\"')
				{
					p_url.erase(0, 1);
				}
			}
			if (!p_url.empty())
			{
				if (p_url.at(p_url.length() - 1) == '\'' || p_url.at(p_url.length() - 1) == '\"')
				{
					p_url.erase(p_url.length() - 1, 1);
				}
			}
			if (!p_url.empty())
			{
				auto el = std::make_unique<element>(m_doc, el_image);
				el->set_attr("src", p_url);
				el->set_attr("style", "display:inline-block");
				el->set_tag_name("img");
				const auto raw = el.get();

				if (!append_child(std::move(el)))
				{
					raw->parse_attributes();
				}
			}
		}
		break;
		}
	}

	std::string element::resolve_custom_property(const std::string& name) const
	{
		std::string key(name);
		for (auto& c : key) c = static_cast<char>(ascii_lower(static_cast<unsigned char>(c)));

		for (const auto* el = this; el; el = el->m_parent)
		{
			if (!el->m_declared.has_custom()) continue;
			const auto val = el->m_declared.find_custom(key);
			if (!val.empty()) return std::string(val);
		}

		return empty;
	}

} // namespace webvis
