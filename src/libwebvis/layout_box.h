// layout_box.h - The box tree: what the styled DOM generates for layout and paint. Layout and paint walk boxes,
// never elements: a box belongs to the element that generated it, or to none when it is anonymous. Line boxes, the
// floats a block holds and a table's grid hang off the boxes that own them.

#pragma once
#include "core.h"
#include "computed_style.h"
#include "element.h"
#include <memory>

namespace webvis
{

	class layout_box;

	enum box_type
	{
		box_block,
		box_line
	};

	class line_box
	{
	protected:
		box_type m_type;

		int m_box_top;
		int m_box_left;
		int m_box_right;

		layout_box* m_element;
		std::vector<layout_box*> m_items;
		int m_height;
		int m_width;
		int m_line_height;
		font_metrics m_font_metrics;
		int m_baseline;
		text_align m_text_align;

	public:
		line_box(const box_type t, const int top, const int left, const int right, const int line_height,
		         const font_metrics& fm, const text_align align)
		{
			m_type = t;
			m_box_top = top;
			m_box_left = left;
			m_box_right = right;
			m_element = nullptr;
			m_height = 0;
			m_width = 0;
			m_font_metrics = fm;
			m_line_height = line_height;
			m_baseline = 0;
			m_text_align = align;
		}

		int bottom() { return m_box_top + height(); }
		int top() { return m_box_top; }
		int right() { return m_box_left + width(); }
		int left() { return m_box_left; }

		box_type get_type() const { return m_type; };

		int height() const;
		int width() const;

		void add_element(layout_box* el);
		bool can_hold(layout_box* el, white_space ws) const;
		// How many words at the end of this line no break may separate from `next`, which does not fit after them.
		size_t glued_tail(const layout_box* next) const;
		// Whether the last `count` items are all this line shows.
		bool holds_only(size_t count) const;
		// Takes the last `count` items off this line, for the next.
		void take_tail(size_t count, std::vector<layout_box*>& tail);
		void finish(bool last_box = false);
		bool is_empty() const;
		int baseline() const;
		void get_elements(std::vector<layout_box*>& els);
		int top_margin() const;
		int bottom_margin() const;
		void y_shift(int shift);
		void new_width(int left, int right, std::vector<layout_box*>& els);

	private:
		layout_box* get_last_space();
		bool is_break_only() const;
		// Whether no break may fall between `item` and `after`, the next on the line.
		static bool glued(const layout_box* item, const layout_box* after);
	};

	struct table_row
	{
		int height;
		int border_top;
		int border_bottom;
		layout_box* el_row;
		int top;
		int bottom;

		table_row()
		{
			top = 0;
			bottom = 0;
			border_bottom = 0;
			border_top = 0;
			height = 0;
			el_row = nullptr;
		}

		table_row(const int h, layout_box* row)
		{
			height = h;
			el_row = row;
			border_bottom = 0;
			border_top = 0;
			top = 0;
			bottom = 0;
		}

		table_row(const table_row& val)
		{
			top = val.top;
			bottom = val.bottom;
			border_bottom = val.border_bottom;
			border_top = val.border_top;
			height = val.height;
			el_row = val.el_row;
		}
	};

	struct table_column
	{
		int min_width;
		int max_width;
		int width;
		css_length css_width;
		int border_left;
		int border_right;
		int left;
		int right;

		table_column()
		{
			left = 0;
			right = 0;
			border_left = 0;
			border_right = 0;
			min_width = 0;
			max_width = 0;
			width = 0;
			css_width.predef(0);
		}

		table_column(const int min_w, const int max_w)
		{
			left = 0;
			right = 0;
			border_left = 0;
			border_right = 0;
			max_width = max_w;
			min_width = min_w;
			width = 0;
			css_width.predef(0);
		}

		table_column(const table_column& val)
		{
			left = val.left;
			right = val.right;
			border_left = val.border_left;
			border_right = val.border_right;
			max_width = val.max_width;
			min_width = val.min_width;
			width = val.width;
			css_width = val.css_width;
		}
	};

	class table_column_accessor_max_width
	{
	public:
		int& get(table_column& col);
	};

	class table_column_accessor_min_width
	{
	public:
		int& get(table_column& col);
	};

	class table_column_accessor_width
	{
	public:
		int& get(table_column& col);
	};

	struct table_cell
	{
		layout_box* el;
		int colspan;
		int rowspan;
		int min_width;
		int min_height;
		int max_width;
		int max_height;
		int width;
		int height;

		margins borders;

		table_cell()
		{
			min_width = 0;
			min_height = 0;
			max_width = 0;
			max_height = 0;
			width = 0;
			height = 0;
			colspan = 1;
			rowspan = 1;
			el = nullptr;
		}

		table_cell(const table_cell& val)
		{
			el = val.el;
			colspan = val.colspan;
			rowspan = val.rowspan;
			width = val.width;
			height = val.height;
			min_width = val.min_width;
			min_height = val.min_height;
			max_width = val.max_width;
			max_height = val.max_height;
			borders = val.borders;
		}
	};

	class table_grid
	{
		int m_rows_count = 0;
		int m_cols_count = 0;

		std::vector<std::vector<table_cell>> m_cells;
		std::vector<table_column> m_columns;
		std::vector<table_row> m_rows;

	public:
		table_grid() {}

		void clear();
		void begin_row(layout_box* row);
		void add_cell(layout_box* el);
		bool is_rowspanned(int r, int c);
		void finish();

		table_cell* cell(int t_col, int t_row);
		table_column& column(const int c) { return m_columns[c]; }
		table_row& row(const int r) { return m_rows[r]; }

		int rows_count() { return m_rows_count; }
		int cols_count() { return m_cols_count; }

		void distribute_max_width(int width, int start, int end);
		void distribute_min_width(int width, int start, int end);
		void distribute_width(int width, int start, int end);
		int calc_table_width(int block_width, bool is_auto);
		void calc_horizontal_positions(const margins& table_borders, border_collapse bc, int bdr_space_x);
		void calc_vertical_positions(const margins& table_borders, border_collapse bc, int bdr_space_y);

		template <class table_column_accessor>
		void distribute_width(const int width, const int start, const int end, table_column_accessor& acc)
		{
			if (!(start >= 0 && start < m_cols_count && end >= 0 && end < m_cols_count) || start > end)
			{
				return;
			}

			int cols_width = 0;
			for (int col = start; col <= end; col++)
			{
				cols_width += m_columns[col].max_width;
			}

			int add = width / (end - start + 1);
			int added_width = 0;
			for (int col = start; col <= end; col++)
			{
				if (cols_width)
				{
					add = round_f(static_cast<float>(width) *
					              (static_cast<float>(m_columns[col].max_width) / static_cast<float>(cols_width)));
				}
				added_width += add;
				acc.get(m_columns[col]) += add;
			}
			if (added_width < width)
			{
				acc.get(m_columns[start]) += width - added_width;
			}
		}
	};

	class element;
	class background;
	class display_list;

	// A box of the box tree. An element that display does not hide generates one, a text node one per run of text,
	// and the tree builder adds anonymous boxes (m_element null) where CSS needs a box no element gave. Layout sets
	// each box's position relative to its parent's content box; paint and hit testing walk the boxes.
	class layout_box
	{
		friend class line_box;
		friend class table_grid;
		friend class element;

	protected:
		enum element_type m_type;
		layout_box* m_parent = nullptr;
		document& m_doc;
		// The element this box was generated for: null for an anonymous box, or once the element is gone.
		element* m_element;
		std::shared_ptr<const computed_style> m_css;

		position m_pos;
		margins m_margins;
		margins m_padding;
		margins m_borders;
		bool m_skip = false;
		// A table box whose style is the part of its element's its captions' wrapper left it.
		bool m_split_style = false;
		std::vector<std::unique_ptr<layout_box>> m_children;

		// A text box's text: its text node's, which outlives it but for generated content restyled away. A list
		// marker's is its own, kept in m_transformed_text.
		std::string_view m_text;
		std::string m_transformed_text;
		size m_size;
		text_transform m_text_transform = text_transform_none;
		bool m_use_transformed = false;
		bool m_draw_spaces = true;
		// A list item's marker, laid out beside its first line and painted with it.
		std::unique_ptr<layout_box> m_marker;
		std::vector<floated_box> m_floats_left;
		std::vector<floated_box> m_floats_right;
		std::vector<layout_box*> m_positioned;

		line_box* m_box = nullptr;
		std::vector<std::unique_ptr<line_box>> m_boxes;

		int_int_cache m_cache_line_left;
		int_int_cache m_cache_line_right;

		// Only a table builds a grid, so it is allocated on first use rather than costing every box.
		std::unique_ptr<table_grid> m_grid;
		// The width a table gives every cell of a column that one of them declares a width for.
		std::optional<css_length> m_column_width;

		// What a box that holds its floats remembers of its layouts, made on its first: the last layout - what it
		// was given, what it returned, and the place and edges it left the box with before its parent placed it -
		// which render() puts back for the same inputs, and the widths measure() found. Both hold until
		// mark_dirty() or a new layout epoch says something they depend on changed.
		struct layout_memo
		{
			int epoch = -1;
			int x = 0;
			int y = 0;
			int max_width = 0;
			bool second_pass = false;
			int width = 0;
			position pos;
			margins margin;
			margins padding;
			margins border;
		};
		struct measured_width
		{
			int epoch = -1;
			int available = 0;
			int width = 0;
		};
		struct layout_cache
		{
			layout_memo memo;
			measured_width measured[2];
		};
		std::unique_ptr<layout_cache> m_cache;
		// How far apply_vertical_align moved the line boxes, undone before it moves them again.
		int m_valign_shift = 0;

	public:
		layout_box(document& doc, element* el, enum element_type type, std::shared_ptr<const computed_style> css);
		~layout_box();
		layout_box(const layout_box&) = delete;
		layout_box& operator=(const layout_box&) = delete;

		// The box tree a styled DOM generates, rooted at the root element's box. layout_box.cpp.
		static std::unique_ptr<layout_box> build(element& root);

		table_grid& grid();

		const computed_style& computed() const { return *m_css; }

		const inherited_style& inherited() const { return computed().inherited; }

		// The element this box was generated for, or null for an anonymous box.
		element* get_element() const { return m_element; }
		// The element an event at this box goes to: the nearest that is not text or generated content.
		element* event_target() const;
		// An attribute of the element this box was generated for; empty for an anonymous box.
		std::string_view attr(std::string_view name, std::string_view def = {}) const;
		const std::string& tag() const;
		// The image an image box shows: its element's.
		const std::string& image_src() const;

		bool collapse_bottom_margin() const;
		bool collapse_top_margin() const;
		bool in_normal_flow() const;
		bool is_inline_box() const;
		bool is_positioned() const;
		bool is_visible() const;
		bool skip() const { return m_skip; }
		void skip(bool val) { m_skip = val; }
		layout_box* parent() const { return m_parent; }

		int border_bottom() const;
		int border_left() const;
		int border_right() const;
		int border_top() const;
		int bottom() const;
		int calc_width(int defVal) const;
		int content_margins_bottom() const;
		int content_margins_left() const;
		int content_margins_right() const;
		int content_margins_top() const;
		int finish_last_box(bool end_of_render = false);
		int get_cleared_top(const layout_box* el, int line_top);
		int get_inline_shift_left();
		int get_inline_shift_right();
		int height() const;
		int left() const;
		int margin_bottom() const;
		int margin_left() const;
		int margin_right() const;
		int margin_top() const;
		int new_box(const layout_box* el, int max_width);
		int padding_bottom() const;
		int padding_left() const;
		int padding_right() const;
		int padding_top() const;
		int right() const;
		int top() const;
		int width() const;
		margins get_borders() const;
		margins get_margins() const;
		margins get_paddings() const;
		position get_placement() const;
		font_handle get_font(font_metrics* fm = nullptr);
		const background* get_background(bool own_only = false);

		bool fetch_positioned();
		bool get_predefined_height(int& p_height) const;
		bool have_inline_child();
		bool is_body() const { return m_type == el_body; };
		bool is_break() const;
		element_type type() const { return m_type; }
		bool is_text_node() const { return m_type == el_text || m_type == el_space; }
		bool is_ancestor(const layout_box* el) const;
		bool is_first_child_inline(const layout_box* el);
		bool is_floats_holder() const;
		bool is_last_child_inline(const layout_box* el);
		bool is_point_inside(int x, int y);
		bool is_replaced() const;
		bool is_white_space() const;
		std::string_view text() const { return m_text; }
		css_length get_css_bottom() const;
		css_length get_css_height() const;
		css_length get_css_left() const;
		css_length get_css_right() const;
		css_length get_css_top() const;
		css_length get_css_width() const;
		css_offsets get_css_offsets() const;
		element_clear get_clear() const;
		element_float get_float() const;
		element_position get_element_position(css_offsets* offsets = nullptr) const;
		int find_next_line_top(int top, int width, int def_right);
		int get_base_line() const;
		int get_floats_height(element_float el_float = float_none) const;
		int get_font_size() const;
		int get_left_floats_height() const;
		int get_line_left(int y);
		int get_line_right(int y, int def_right);
		int get_right_floats_height() const;
		int get_zindex() const;
		int line_height() const;
		int place_element(layout_box* el, int max_width);
		// Lays this box out at (x, y) in its parent's content box, no wider than max_width, and returns the width
		// it takes. layout_block.cpp.
		int render(int x, int y, int max_width, bool second_pass = false);
		// The width render(0, 0, available) returns, measured once until something in the box changes: its
		// min-content width for an available width of 1. It may leave the box laid out at any width, so only what
		// it returns may be used.
		int measure(int available);
		// Something in this box changed in a way layout sees: it and every box around it forget their last layout.
		void mark_dirty();
		// The boxes of el's subtree, after a restyle of it, given the styles it has now where only the paint or
		// the layout changes: what was needed, or style_change::boxes when the tree must be built again.
		static style_change apply_restyle(element& el);
		// The boxes showing an image that arrived, and the list items marked with it, laid out again.
		void image_arrived(const std::string& url);
		int render_inline(layout_box* container, int max_width);
		// Lays the grid items out in a content box content_width wide, sets this box's content height and returns
		// the width its tracks take. layout_grid.cpp.
		int layout_grid(int content_width);
		// A flex or grid container lays its children out as items, each a formatting context of its own.
		bool lays_out_items() const
		{
			return computed().display == display_flex || computed().display == display_inline_flex ||
			       computed().grid_container;
		}
		overflow get_overflow() const;
		size_t get_children_count() const { return m_children.size(); }
		layout_box* get_child(const int idx) const { return m_children[idx].get(); }
		layout_box* get_child_by_point(int x, int y, int client_x, int client_y, draw_flag flag, int zindex);
		layout_box* get_element_by_point(int x, int y, int client_x, int client_y);
		style_display get_display() const;
		vertical_align get_vertical_align() const;
		visibility get_visibility() const;
		void add_float(layout_box* el, int x, int y);
		void add_positioned(layout_box* el);
		void apply_vertical_align();
		void calc_document_size(size& sz, int x = 0, int y = 0);
		void calc_outlines(int parent_width);
		void resolve_box_edges(int parent_width);
		void draw(display_list& list, int x, int y, const position* clip);
		void draw_background(display_list& list, int x, int y, const position* clip);
		void draw_children(display_list& list, int x, int y, const position* clip, draw_flag flag, int zindex);
		void draw_stacking_context(display_list& list, int x, int y, const position* clip, bool with_positioned);
		void get_content_size(size& sz, int max_width);
		void get_inline_boxes(position::vector& boxes);
		void get_line_left_right(int y, int def_right, int& ln_left, int& ln_right);
		void get_redraw_box(position& pos, int x = 0, int y = 0);
		// Document-space boxes to repaint for a change to this box's style.
		void get_redraw_boxes(position::vector& boxes);
		void render_positioned(render_type rt = render_all);
		void set_css_width(const css_length& w);
		void update_floats(int dy, layout_box* parent);
		white_space get_white_space() const;

	protected:
		int fix_line_width(int max_width, element_float flt);
		void init_background_paint(position pos, background_paint& bg_paint, const background* bg);
		// Where the marker goes, relative to this list item's content box.
		void place_marker();
		void draw_list_marker(display_list& list, const position& pos);
		// The marker a list item draws: none for anything else.
		list_style_type marker_style() const
		{
			return computed().display == display_list_item ? computed().inherited.list_style_type
			                                               : list_style_type_none;
		}

	private:
		void remember_width(int available, int width);
		// The formatting contexts and replaced boxes render() chooses between; each returns the width it takes.
		int layout_block(int x, int y, int max_width, bool second_pass); // layout_block.cpp
		int layout_image(int x, int y, int max_width);                   // layout_block.cpp
		int layout_svg(int x, int y, int max_width);                     // layout_block.cpp
		int layout_table(int x, int y, int max_width);                   // layout_table.cpp
		int layout_flex(int x, int y, int max_width);                    // layout_flex.cpp

		// Builds this box's children from its element's: build() and the boxes it adds.
		void build_children(element& el);
		// Appends the boxes of el's children: their own, or their children's for display: contents.
		void add_child_boxes(element& el, bool& after_space);
		// The used edges from the computed ones, until layout resolves their percentages.
		void init_edges();
		std::unique_ptr<layout_box> make_anonymous(style_display display, element_type type = el_anonymous);
		// Gives table parts the anonymous rows, cells and tables CSS 2.1 17.2.1 says they lack.
		void fix_table_children();
		// A table with captions, in the wrapper box that holds them; any other box as it is.
		std::unique_ptr<layout_box> wrap_captions(std::unique_ptr<layout_box> table);
		// Forgets the boxes of a subtree that generates none.
		static void forget_boxes(element& el);
		// A text box's transformed text and size, measured in its parent's font.
		void init_text();
		// A table's grid of rows and cells.
		void init();
	};

	class element_zindex_sort
	{
	public:
		bool operator()(const layout_box* lhs, const layout_box* rhs) const
		{
			return lhs->get_zindex() < rhs->get_zindex();
		}
	};

	inline int layout_box::right() const
	{
		return left() + width();
	}

	inline int layout_box::left() const
	{
		return m_pos.left() - margin_left() - m_padding.left - m_borders.left;
	}

	inline int layout_box::top() const
	{
		return m_pos.top() - margin_top() - m_padding.top - m_borders.top;
	}

	inline int layout_box::bottom() const
	{
		return top() + height();
	}

	inline int layout_box::height() const
	{
		return m_pos.height + margin_top() + margin_bottom() + m_padding.height() + m_borders.height();
	}

	inline int layout_box::width() const
	{
		return m_pos.width + margin_left() + margin_right() + m_padding.width() + m_borders.width();
	}

	inline int layout_box::content_margins_top() const
	{
		return margin_top() + m_padding.top + m_borders.top;
	}

	inline int layout_box::content_margins_bottom() const
	{
		return margin_bottom() + m_padding.bottom + m_borders.bottom;
	}

	inline int layout_box::content_margins_left() const
	{
		return margin_left() + m_padding.left + m_borders.left;
	}

	inline int layout_box::content_margins_right() const
	{
		return margin_right() + m_padding.right + m_borders.right;
	}

	inline margins layout_box::get_paddings() const
	{
		return m_padding;
	}

	inline margins layout_box::get_borders() const
	{
		return m_borders;
	}

	inline int layout_box::padding_top() const
	{
		return m_padding.top;
	}

	inline int layout_box::padding_bottom() const
	{
		return m_padding.bottom;
	}

	inline int layout_box::padding_left() const
	{
		return m_padding.left;
	}

	inline int layout_box::padding_right() const
	{
		return m_padding.right;
	}

	inline bool layout_box::in_normal_flow() const
	{
		if (get_element_position() != element_position_absolute && get_display() != display_none)
		{
			return true;
		}
		return false;
	}

	inline int layout_box::border_top() const
	{
		return m_borders.top;
	}

	inline int layout_box::border_bottom() const
	{
		return m_borders.bottom;
	}

	inline int layout_box::border_left() const
	{
		return m_borders.left;
	}

	inline int layout_box::border_right() const
	{
		return m_borders.right;
	}

	inline int layout_box::margin_top() const
	{
		return m_margins.top;
	}

	inline int layout_box::margin_bottom() const
	{
		return m_margins.bottom;
	}

	inline int layout_box::margin_left() const
	{
		return m_margins.left;
	}

	inline int layout_box::margin_right() const
	{
		return m_margins.right;
	}

	inline margins layout_box::get_margins() const
	{
		margins ret;
		ret.left = margin_left();
		ret.right = margin_right();
		ret.top = margin_top();
		ret.bottom = margin_bottom();

		return ret;
	}

	inline bool layout_box::is_positioned() const
	{
		return get_element_position() > element_position_static;
	}

	inline bool layout_box::is_visible() const
	{
		return !(m_skip || get_display() == display_none || get_visibility() != visibility_visible);
	}

	template <class t_go_inside, class t_select> class elements_iterator
	{
		struct stack_item
		{
			int idx;
			layout_box* el;
		};

		std::vector<stack_item> m_stack;

		layout_box* m_el;
		int m_idx;

		t_go_inside& m_go_inside;
		t_select& m_select;

	public:
		elements_iterator(layout_box* el, t_go_inside& go_inside, t_select& select) :
			m_el(el), m_idx(-1), m_go_inside(go_inside), m_select(select)
		{
		}

		layout_box* next(const bool ret_parent = true)
		{
			next_idx();

			while (m_idx < static_cast<int>(m_el->get_children_count()))
			{
				auto el = m_el->get_child(m_idx);

				if (el->get_children_count() && m_go_inside.select(el))
				{
					stack_item si;
					si.idx = m_idx;
					si.el = m_el;
					m_stack.push_back(si);
					m_el = el;
					m_idx = -1;
					if (ret_parent)
					{
						return el;
					}
					next_idx();
				}
				else if (m_select.select(m_el->get_child(m_idx)))
				{
					return m_el->get_child(m_idx);
				}
				else
				{
					next_idx();
				}
			}

			return nullptr;
		}

	private:
		void next_idx()
		{
			m_idx++;

			while (m_idx >= static_cast<int>(m_el->get_children_count()) && m_stack.size())
			{
				auto si = m_stack.back();
				m_stack.pop_back();

				m_idx = si.idx;
				m_el = si.el;
				m_idx++;
			}
		}
	};

	class go_inside_inline
	{
	public:
		bool select(const layout_box* el)
		{
			return el->get_display() == display_inline || el->get_display() == display_inline_text;
		}
	};

	class go_inside_table
	{
	public:
		bool select(const layout_box* el)
		{
			return el->get_display() == display_table_row_group || el->get_display() == display_table_header_group ||
			       el->get_display() == display_table_footer_group;
		}
	};

	class table_rows_selector
	{
	public:
		bool select(const layout_box* el) { return el->get_display() == display_table_row; }
	};

	class table_cells_selector
	{
	public:
		bool select(const layout_box* el) { return el->get_display() == display_table_cell; }
	};

} // namespace webvis
