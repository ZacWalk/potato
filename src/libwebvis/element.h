// element.h - The DOM: an element node with its attributes and children, the cascade's results for it (declared
// values and the shared computed style), selector matching, generated content and pointer events. Layout and paint
// work on the box tree the styled elements generate: layout_box.h.

#pragma once
#include "core.h"
#include "style.h"
#include "computed_style.h"
#include <memory>

namespace webvis
{

	class element;
	class layout_box;

	enum element_type
	{
		el_html,
		el_anchor,
		el_base,
		el_before,
		el_after,
		el_body,
		el_break,
		el_cdata,
		el_comment,
		el_div,
		el_font,
		el_image,
		el_link,
		el_para,
		el_script,
		el_space,
		el_style,
		el_svg,
		el_table,
		el_td,
		el_text,
		el_title,
		el_tr,
		// Boxes no element is: a list item's marker, an anonymous box the box tree adds, and the box around a
		// table and its captions.
		el_marker,
		el_anonymous,
		el_table_wrapper
	};

	class element
	{
		friend class layout_box;

	protected:
		enum element_type m_type;
		element* m_parent;
		document& m_doc;

		bool m_skip;
		bool m_loaded;
		std::vector<std::unique_ptr<element>> m_children;

		std::string m_id;
		std::string m_class;
		std::string m_text;
		std::string m_src;
		std::string m_tag;
		// The declarations that won the cascade for this element.
		declared_values m_declared;
		// The style attribute's declarations, parsed when the attribute is set.
		std::unique_ptr<style> m_inline_style;
		// What the attributes say of the style, as <td width> and <font color> do: the first the cascade takes.
		std::unique_ptr<style> m_hints;
		// Every property's computed value; shared with the siblings styled the same. Text nodes, and elements not
		// styled yet, have the initial values.
		std::shared_ptr<const computed_style> m_css = computed_style::shared_initial();
		std::map<std::string, std::string, ltstr_sv> m_attrs;
		std::vector<std::string> m_pseudo_classes;
		std::vector<used_selector> m_used_styles;
		// The box this element generated in the last box tree: null when it generated none.
		layout_box* m_layout = nullptr;

	public:
		// The computed style. A text node has none of its own, and an element nothing has styled yet has the
		// initial values.
		const computed_style& computed() const { return *m_css; }

		// The computed inherited properties: a text node's are its parent's.
		const inherited_style& inherited() const
		{
			return is_text_node() && m_parent ? m_parent->computed().inherited : computed().inherited;
		}

		element(document& doc, enum element_type, std::string text = empty);
		~element();
		element(const element&) = delete;
		element& operator=(const element&) = delete;

		element* parent() const { return m_parent; }
		void parent(element* par) { m_parent = par; }
		bool skip() const { return m_skip; }
		// The box this element generated, or null when display hides it or no layout has run.
		layout_box* box() const { return m_layout; }

		// Null when the child was taken; a refused node is handed back so a caller
		// holding a raw pointer to it can keep that pointer valid.
		std::unique_ptr<element> append_child(std::unique_ptr<element> el);
		bool append_space(std::string_view val);
		bool append_text(std::string_view val);

		// Restyles the elements whose pseudo-class state changed which rules match, adding the document-space boxes
		// to repaint.
		bool find_styles_changes(position::vector& redraw_boxes);
		bool is_ancestor(const element* el);
		bool is_body() const { return m_type == el_body; };
		element_type type() const { return m_type; }
		bool is_text_node() const { return m_type == el_text || m_type == el_space; }
		// A space that collapses: a text box for it is dropped after another.
		bool is_white_space() const;
		bool is_nth_child(const element* el, int num, int off, bool of_type);
		bool is_nth_last_child(const element* el, int num, int off, bool of_type);
		bool is_only_child(const element* el, bool of_type);
		bool on_lbutton_down();
		bool on_lbutton_up();
		bool on_mouse_leave();
		bool on_mouse_over();
		bool set_pseudo_class(const std::string& pclass, bool add);
		const std::string& get_tag_name() const { return m_tag; }
		// The image an <img> shows, or a <video>'s poster frame.
		const std::string& src() const { return m_src; }
		const std::string& text() const { return m_text; }
		std::string_view get_attr(std::string_view name, std::string_view def = {}) const;
		std::string get_cursor() const;
		std::string get_style_property(prop_id name, bool inherited, std::string_view def = {}) const;
		std::string get_text() const;
		style_display get_display() const { return is_text_node() ? display_inline_text : computed().display; }
		white_space get_white_space() const
		{
			if (!is_text_node()) return computed().inherited.white_space;
			return m_parent ? m_parent->get_white_space() : white_space_normal;
		}
		int select(const css_element_selector& selector, bool apply_pseudo = true);
		int select(const css_selector& selector, bool apply_pseudo = true);
		size_t get_children_count() const { return m_children.size(); }
		element* get_child(const int idx) const { return m_children[idx].get(); }
		element* find_adjacent_sibling(const element* el, const css_selector& selector, bool apply_pseudo = true,
		                               bool* is_pseudo = nullptr);
		element* find_ancestor(const css_selector& selector, bool apply_pseudo = true, bool* is_pseudo = nullptr);
		element* find_sibling(const element* el, const css_selector& selector, bool apply_pseudo = true,
		                      bool* is_pseudo = nullptr);
		void add_style(const std::shared_ptr<style>& st);
		void apply_stylesheet(const css& styles);
		// The cascade below this element, with the ancestors' features in the filter. element.cpp.
		void apply_stylesheet(const css& styles, ancestor_filter& ancestors);
		void on_click();
		void parse_attributes();
		void add_presentational_hints();
		// Every computed style in this subtree, from the declarations the cascade gave each element.
		void parse_styles();
		void refresh_styles();
		void set_attr(std::string_view name, std::string_view val);
		void set_data(std::string_view data);
		void set_tag_name(std::string_view tag);
		// A list item's number among its list's items, counting from the list's start and the items' values.
		int list_item_ordinal() const;
		std::string list_marker_text() const;
		// The marker for the item numbered `ordinal`.
		std::string list_marker_text(int ordinal) const;
		// The marker a list item draws: none for anything else.
		list_style_type marker_style() const
		{
			return computed().display == display_list_item ? computed().inherited.list_style_type
			                                               : list_style_type_none;
		}

	protected:
		void remove_before_after();
		// Gives a selector that matched (select() said `apply`) its declarations: to this element, or to its
		// ::before or ::after when it names one. True when it styled this element itself.
		bool apply_selector(const css_selector& sel, int apply);
		// After the cascade: drops a ::before or ::after whose content is none or normal, as a browser never
		// generates one, and builds the others' children from their content.
		void generate_pseudo_content();
		void add_content(std::string_view content);
		void add_text(std::string_view txt);
		void add_function(const std::string& fnc, const std::string& params);
		// The presentational hints, made on first use.
		style& hints()
		{
			if (!m_hints) m_hints = std::make_unique<style>();
			return *m_hints;
		}

		std::string resolve_custom_property(const std::string& name) const;
		// The value with every var() replaced by the custom property it names, or its fallback.
		std::string substitute_vars(std::string_view value) const;
		// Every property's computed value, from the parent's and the declarations that won, or the style of an
		// element decided by the same: computed_style.cpp.
		void compute_style();
		void init_font(computed_style& cs, const computed_style* parent);

		element* get_element_before();
		element* get_element_after();
	};

} // namespace webvis
