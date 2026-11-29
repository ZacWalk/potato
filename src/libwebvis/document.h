// document.h - HTML scanner/tokenizer, HTML parser with implicit tag closing,
// and the document model that owns the DOM tree and manages fonts and
// stylesheets. Resources are fetched through webvis::host, so nothing here
// knows about sockets or files.

#pragma once
#include "core.h"
#include "element.h"
#include "layout_box.h"
#include "display_list.h"

namespace webvis
{

	class document;

	//|
	//| simple and fast XML/HTML scanner/tokenizer
	//|
	//| (C) Andrew Fedoniouk @ terrainformatica.com
	//|

	struct html_entities
	{
		char szCode[20];
		char32_t Code;
	};

	extern html_entities g_html_entities[];

	enum token_type
	{
		TT_ERROR = -1,
		TT_EOF = 0,

		TT_TAG_START,     // <tag ...
		TT_TAG_END,       // </tag>
		TT_TAG_END_EMPTY, // <tag ... />
		TT_ATTR,          // <tag attr="value" >
		TT_WORD,
		TT_SPACE,

		TT_DATA, // content of followings:

		TT_COMMENT_START,
		TT_COMMENT_END, // after "<!--" and "-->"
		TT_CDATA_START,
		TT_CDATA_END, // after "<![CDATA[" and "]]>"
		TT_PI_START,
		TT_PI_END, // after "<?" and "?>"
		TT_ENTITY_START,
		TT_ENTITY_END, // after "<!ENTITY" and ">"
		TT_DOCTYPE_START,
		TT_DOCTYPE_END, // after "<!DOCTYPE" and ">"
	};

	// Zero-copy HTML tokenizer. Walks a UTF-8 buffer owned by the caller (the
	// document's source text) and returns string_views into it. Values that needed
	// entity decoding point into an internal scratch buffer valid until the next
	// get_token() call.
	class html_scanner
	{
	public:
		explicit html_scanner(const std::string_view src) : m_src(src) {}

		token_type get_token() { return (this->*m_scan)(); }

		std::string_view get_value() const { return m_value; }
		std::string_view get_tag_name() const { return m_tag_name; }
		std::string_view get_attr_name() const { return m_attr_name; }

	private:
		using scan_function = token_type (html_scanner::*)();

		std::string_view m_src;
		size_t m_pos = 0;

		std::string_view m_value;
		std::string_view m_tag_name;
		std::string_view m_attr_name;

		std::string m_decoded;    // scratch for values containing entities
		std::string m_tag_store;  // lowercased tag name
		std::string m_attr_store; // lowercased attribute name

		scan_function m_scan = &html_scanner::scan_text;
		std::string_view m_close;        // closing delimiter for the current raw region
		token_type m_end_token = TT_EOF; // token emitted once that region ends
		bool m_got_tail = false;

		static bool is_ws(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

		static char lower(const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

		bool at_end() const { return m_pos >= m_src.size(); }
		char peek() const { return m_pos < m_src.size() ? m_src[m_pos] : '\0'; }

		// Byte length of the UTF-8 sequence starting at `at`.
		size_t seq_len(const size_t at) const
		{
			const auto b = static_cast<uint8_t>(m_src[at]);
			const size_t n = b < 0x80             ? 1
			                 : (b & 0xE0) == 0xC0 ? 2
			                 : (b & 0xF0) == 0xE0 ? 3
			                 : (b & 0xF8) == 0xF0 ? 4
			                                      : 1;
			return std::min(n, m_src.size() - at);
		}

		uint32_t codepoint_at(const size_t at) const
		{
			const size_t n = seq_len(at);
			const auto b0 = static_cast<uint8_t>(m_src[at]);
			if (n == 1) return b0;
			uint32_t cp = b0 & (0xFF >> (n + 1));
			for (size_t i = 1; i < n; ++i) cp = (cp << 6) | (static_cast<uint8_t>(m_src[at + i]) & 0x3F);
			return cp;
		}

		void skip_ws()
		{
			while (m_pos < m_src.size() && is_ws(m_src[m_pos])) ++m_pos;
		}

		bool starts_ci(size_t at, std::string_view with) const;
		size_t find_ci(std::string_view needle, size_t from) const;

		// m_pos points just past '&' on entry. Appends the replacement to `out`.
		bool decode_entity(std::string& out);
		void scan_attr_value();
		token_type enter_content();

		token_type scan_text();
		token_type scan_tag();
		token_type scan_attributes();
		token_type scan_raw_text();
		token_type scan_delimited();
		token_type scan_markup_decl();
	};

	class renderer;
	class element;

	struct stop_tags_t
	{
		const char* tags;
		const char* stop_parent;
	};

	struct omitted_end_tags_t
	{
		const char* tag;
		const char* followed_tags;
	};

	// A structural summary of a laid-out tree. Everything here is derived from box
	// geometry alone, so it can be gathered headlessly and compared between runs.
	struct layout_stats
	{
		int elements = 0;
		int text_nodes = 0;
		int images = 0;
		int max_depth = 0;

		// Right-most edge any visible box reaches. Should stay within the viewport
		// for a page that lays out correctly at this width.
		int right_edge = 0;

		int overflow_x = 0;      // boxes extending past the viewport
		int negative_x = 0;      // boxes starting left of the origin
		int zero_area_text = 0;  // text that was laid out with no area to draw in
		int unsized_image = 0;   // <img> that ended up with no box
		int negative_size = 0;   // boxes with a negative width or height
		int hidden_subtrees = 0; // display:none roots, not descended into
	};

	class document : public std::enable_shared_from_this<document>
	{
		view_host& m_view;
		host& m_host;

		std::shared_ptr<element> m_root;
		// The boxes m_root generated in the last cascade. Declared after the root, so it goes first.
		std::unique_ptr<layout_box> m_layout_root;
		// The box tree has to be built again before the next layout: an element was restyled since.
		bool m_layout_tree_dirty = true;
		// Bumped when what every layout reads from the document changes - the viewport - so no box's memo of its
		// last layout holds any more.
		int m_layout_epoch = 0;
		// A restyle changed what layout makes of some boxes: the next draw lays the page out again first, at the
		// width the last layout had.
		bool m_layout_needed = false;
		int m_last_render_width = 0;
		// What the last paint walk recorded; it views the box tree's text, so it goes with the tree. Recorded again
		// before the next draw once a layout, a restyle or an image that arrived changes what paint would draw.
		display_list m_display_list;
		bool m_display_list_dirty = true;
		std::map<std::string, font_item, ltstr> m_fonts;
		std::mutex m_fonts_mutex;
		css m_styles;
		web_color m_def_color;
		size m_size;
		position m_client_pos;

		position::vector m_fixed_boxes;
		std::vector<std::shared_ptr<media_query_list>> m_media_lists;
		element* m_over_element;

		std::string m_source; // decoded UTF-8 page text; the DOM points into this
		std::string m_url;
		std::string m_caption;
		std::string m_cursor;
		std::string m_base_path;

		// UI thread only: the cascade has to run again before the next layout, because the tree, a stylesheet or the
		// media the lists were evaluated against changed.
		bool m_styles_dirty = true;
		// What the media lists were last evaluated against.
		media_features m_media;
		// Stylesheets in document order: each <style> and <link> takes the next as the parser meets it, so a sheet
		// that arrives late still cascades in the place it was named.
		int m_next_sheet = 1;

	public:
		// How many elements the last cascade gave a computed style of their own, and how many shared one.
		struct style_counts
		{
			int computed = 0;
			int shared = 0;
		};
		style_counts m_style_counts;

		// The computed styles of one cascade, by what decides them: the parent's style, the kind of element and the
		// declarations that won. An element decided by the same shares the style resolved first. The key holds its
		// parent's style, so no freed style's address can come to stand for another's.
		struct style_key
		{
			std::shared_ptr<const computed_style> parent;
			int type = 0;
			std::vector<const declaration*> values;

			bool operator==(const style_key& other) const
			{
				return parent == other.parent && type == other.type && values == other.values;
			}
		};
		struct style_key_hash
		{
			size_t operator()(const style_key& key) const
			{
				size_t hash = std::hash<const void*>()(key.parent.get()) ^ static_cast<size_t>(key.type) * 0x9E3779B9u;
				for (const auto* value : key.values) hash = hash * 31 + std::hash<const void*>()(value);
				return hash;
			}
		};
		std::unordered_map<style_key, std::shared_ptr<const computed_style>, style_key_hash> m_style_cache;

		// The styles of the boxes no element generates, by the style of the element they are in and their display:
		// anonymous_style(). Built with the box tree.
		struct anonymous_entry
		{
			std::shared_ptr<const computed_style> parent;
			std::shared_ptr<const computed_style> style;
		};
		std::map<std::pair<const computed_style*, int>, anonymous_entry> m_anonymous_styles;

	private:

		std::map<std::string, image_ptr, ltstr> m_images;

		// Measured text by font: a page repeats its words, and measuring through the host is the dearest step of
		// styling a text node. Fonts are never destroyed while the document lives, so a handle stays a valid key.
		// Looked up by a view of the text, so a word measured before costs no copy.
		struct measured_key_hash
		{
			using is_transparent = void;
			size_t operator()(const std::pair<font_handle, std::string_view>& key) const
			{
				return std::hash<std::string_view>()(key.second) ^ (std::hash<font_handle>()(key.first) * 31);
			}
			size_t operator()(const std::pair<font_handle, std::string>& key) const
			{
				return (*this)(std::pair<font_handle, std::string_view>(key.first, key.second));
			}
		};
		struct measured_key_equal
		{
			using is_transparent = void;
			template <class A, class B> bool operator()(const A& a, const B& b) const
			{
				return a.first == b.first && std::string_view(a.second) == std::string_view(b.second);
			}
		};
		std::unordered_map<std::pair<font_handle, std::string>, int, measured_key_hash, measured_key_equal>
			m_text_widths;

	public:
		document(view_host& view);
		~document();

		void clear();
		void load_master_stylesheet(const std::string& str);
		font_handle get_font(const std::string& name, int size, const std::string& weight, const std::string& style,
		                     const std::string& decoration, font_metrics* fm);
		int render(int max_width, render_type rt = render_all);
		void draw(renderer& r, int x, int y, const position* clip);

		web_color get_def_color() { return m_def_color; }

		// Runs the cascade if anything it depends on changed: the tree, a stylesheet, or a media query's answer for
		// the viewport set with client_pos. render() calls it; a caller timing the phases calls it first.
		void update_styles_if_needed();

		// A CSS length in pixels: em against font_size, rem against the root's, the viewport units against the
		// viewport set with client_pos, and a percentage of size.
		int cvt_units(const std::string& str, int fontSize, bool* is_percent = nullptr) const;
		int cvt_units(css_length& val, int fontSize, int size = 0) const;
		// Points to CSS pixels, at the CSS reference of 96 to the inch, whatever the screen's density.
		static int pt_to_px(float pt);

		int width() const;
		int height() const;
		void diagnose_layout() const;
		layout_stats analyse_layout(std::vector<std::string>* samples = nullptr) const;
		std::vector<std::string> dump_boxes(int max_depth) const;
		std::string dump_layout_json() const;

		bool on_mouse_over(int x, int y, int client_x, int client_y, position::vector& redraw_boxes);
		bool on_lbutton_down(int x, int y, int client_x, int client_y, position::vector& redraw_boxes);
		bool on_lbutton_up(int x, int y, int client_x, int client_y, position::vector& redraw_boxes);
		bool on_mouse_leave(position::vector& redraw_boxes);

		// Document-space top of what a URL fragment names: the first element with
		// that id, or an <a> with that name. -1 when nothing visible matches.
		int anchor_top(std::string_view name) const;

		// Document-space box of the first word of the first visible link whose text contains `text`: where a
		// pointer clicks it. Empty when there is none.
		position link_box(std::string_view text) const;

		// Where each match of `needle` in the page's text lies, in reading order, as find in page shows them: the
		// boxes of the words a match spans, each cut to its matched part, in document space. Case is ignored for
		// ASCII letters, and a match never runs from one line into the next unless a space joins them.
		std::vector<std::vector<position>> find_text(std::string_view needle);

		element* root() { return m_root.get(); };
		layout_box* layout_root() { return m_layout_root.get(); }
		// The next layout builds the box tree again, and the next draw records the display list again: an element's
		// style changed since the last.
		void request_layout_tree()
		{
			m_layout_tree_dirty = true;
			m_display_list_dirty = true;
		}
		// What the last draw replayed: the paint walk's record of the last layout.
		const display_list& paint_list() const { return m_display_list; }
		// A box's memo of its last layout holds only in the epoch that made it.
		int layout_epoch() const { return m_layout_epoch; }
		// The boxes catch up with a restyle of el's subtree: a repaint, a relayout of what changed, or a new box
		// tree, as the change needs.
		void restyled(element& el);
		// How many boxes the last layout laid out, and how many it put back as an earlier layout left them.
		struct layout_counts
		{
			int laid_out = 0;
			int reused = 0;
		};
		layout_counts m_layout_counts;
		void add_fixed_box(const position& pos);
		void add_media_list(const std::shared_ptr<media_query_list>& list);
		const std::string& url() const { return m_url; };

		void set_caption(const std::string& caption);
		const std::string& caption() const { return m_caption; }
		void set_base_url(const std::string& base_url);
		void link(const element* el);
		// The position in document order a stylesheet about to be named takes; see m_next_sheet.
		int next_sheet() { return m_next_sheet++; }
		void import_css(const std::string& url, const std::string& baseurl, const std::string& media = empty,
		                int sheet = 0);
		void on_anchor_click(const std::string& url, element* el);
		void set_cursor(const std::string& cursor);
		const std::string& cursor() const { return m_cursor; }

		bool is_image_cached(const std::string& src, const std::string& baseurl);
		// The URL an image is loaded and found by: src against base, or the document's base when that is empty.
		std::string image_url(const std::string& src, const std::string& base) const;
		void load_image(const std::string& url, const std::string& base);
		image_ptr find_image(const std::string& url);
		image_ptr find_image(const std::string& url, const std::string& base);

		int text_width(std::string_view text, font_handle hFont);

		position client_pos() const { return m_client_pos; };
		void client_pos(const position& pos)
		{
			if (pos.x != m_client_pos.x || pos.y != m_client_pos.y || pos.width != m_client_pos.width ||
			    pos.height != m_client_pos.height)
				++m_layout_epoch;
			m_client_pos = pos;
		}
		void get_media_features(media_features& media) const;

		static int get_default_font_size() { return 16; }

		static const std::string& get_default_font_name()
		{
			static const std::string name = "Times New Roman";
			return name;
		}

		void set_root(std::unique_ptr<element> r);
		void add_stylesheet(const std::string& text, const std::string& baseurl, const std::string& media,
		                    int sheet = 0);

		// Parse `bytes` (raw, any encoding) as the document source. The decoded
		// UTF-8 text is retained for the lifetime of the document so the DOM can
		// reference it directly.
		static std::shared_ptr<document> create_from_bytes(view_host& view, const std::string& url,
		                                                   std::string_view bytes, std::string_view content_type = {});

		friend class html_view;

	private:
		font_handle add_font(const std::string& name, int size, const std::string& weight, const std::string& style,
		                     const std::string& decoration, font_metrics* fm);

		bool update_media_lists(const media_features& features);
		void update_styles(element* root_el);
		void build_layout_tree();
		void record_display_list();
		// The element under a point: where pointer events go.
		element* element_at(int x, int y, int client_x, int client_y);
		// A stylesheet arrived: the next layout restyles, however many more arrive before it.
		void request_restyle();
	};

	struct layout_result
	{
		int width = 0;
		int height = 0;
		int64_t parse_style_us = 0;
		int64_t layout_us = 0;
		layout_stats stats;
		std::vector<std::string> anomalies;
		std::vector<std::string> box_dump;
		std::string layout_json;
	};

	layout_result layout_html_headless(const std::string& html, int width, int height, bool verbose = false,
	                                   int dump_depth = 0, bool dump_json = false);

	// Lays out a snippet and returns the box of the element with the given id, in
	// document coordinates. An empty box means the id was not found.
	position layout_html_headless_probe(const std::string& html, int width, const std::string& id);

	class parser
	{
		document& m_doc;
		std::unique_ptr<element> m_root;
		std::vector<element*> m_parse_stack;

		// Nodes the tree refused. They stay on the parse stack so tag nesting keeps
		// its shape, so they have to outlive the parse.
		std::vector<std::unique_ptr<element>> m_detached;

		static stop_tags_t m_stop_tags[];
		static omitted_end_tags_t m_omitted_end_tags[];

	public:
		parser(document& d) : m_doc(d)
		{
			m_root = create_element("html");
			m_parse_stack.push_back(m_root.get());
		}

		bool is_stack_empty() const { return m_parse_stack.empty(); };
		std::unique_ptr<element> release_root() { return std::move(m_root); };

		std::unique_ptr<element> create_element(std::string_view tag_name);

		void parse_tag_start(std::string_view tag_name);
		void parse_tag_end(std::string_view tag_name);
		void parse_attribute(std::string_view attr_name, std::string_view attr_value);
		void parse_word(std::string_view val);
		void parse_space(std::string_view val);
		void parse_comment_start();
		void parse_comment_end();
		void parse_cdata_start();
		void parse_cdata_end();
		void parse_data(std::string_view val);
		void parse_push_element(std::unique_ptr<element> el);
		bool parse_pop_element();
		bool parse_pop_element(std::string_view tag, const char* stop_tags = "");
		void parse_pop_void_element();
		void parse_pop_to_parent(const char* parents, const char* stop_parent);
		void parse_close_omitted_end(std::string_view tag);
		void parse_open_omitted_start(std::string_view tag);
	};

} // namespace webvis
