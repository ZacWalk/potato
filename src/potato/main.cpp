// main.cpp - The potato browser application, a libdesktop ui::shell: drawn
// controls form the chrome and one element presents the platform-free
// libwebvis document below them.

#include "pch.h"
#include "capture.h"
#include "webvis_host.h"
#include "document.h"
#include "style.h"

#include "libdesktop/core/base64.h"
#include "libdesktop/render/software.h"
#include "libdesktop/ui/app_bars.h"
#include "libdesktop/ui/completion_box.h"
#include "libdesktop/ui/compose.h"
#include "libdesktop/ui/controls.h"
#include "libdesktop/ui/elements.h"
#include "libdesktop/ui/menu_bar.h"
#include "libdesktop/ui/shell.h"
#include "libdesktop/ui/test_support.h"

#include <condition_variable>
#include <limits>

// The engine lives in namespace webvis; the browser is its only consumer here,
// so it is pulled in wholesale rather than qualified at hundreds of sites.
using namespace webvis;

// Code points of the Fluent UI System Icons font the browser embeds (res/FluentSystemIcons-Resizable.ttf), as
// Diffractor and ImageWalker do, so its symbols are the same on every system: each the 20-pixel outline icon named.
enum class icon_index
{
	none = 0,
	app = 0xE99B,          // globe
	back = 0xE115,         // arrow_left
	forward = 0xE141,      // arrow_right
	refresh = 0xE0BF,      // arrow_clockwise
	home = 0xEA32,         // home
	more = 0xEC72,         // more_horizontal
	open = 0xECF4,         // open
	history = 0xEA2E,      // history
	bookmarks = 0xE272,    // bookmark
	cut = 0xE617,          // cut
	copy = 0xE5D7,         // copy
	paste = 0xE4F2,        // clipboard_paste
	about = 0xEA88,        // info
	exit = 0xE7D1,         // door_arrow_right
	zoom_in = 0xF60F,      // zoom_in
	zoom_out = 0xF611,     // zoom_out
	full_screen = 0xE951,  // full_screen_maximize
	exit_full = 0xE953,    // full_screen_minimize
	find = 0xEFD7,         // search
	previous = 0xE490,     // chevron_up
	next = 0xE488,         // chevron_down
	check = 0xE460,        // checkmark
	checkbox_off = 0xE45C, // checkbox_unchecked
	checkbox_on = 0xE453,  // checkbox_checked
	radio_off = 0xE494,    // circle
	radio_on = 0xEF12,     // radio_button
	close = 0xE6D3,        // dismiss
	maximize = 0xEC2A,     // maximize
	minimize = 0xEB4E,     // line_horizontal_1
	restore = 0xF149,      // square_multiple
};

namespace
{
	// The one host instance, handed to libwebvis before any document exists.
	potato_host g_host;

	struct browser_options
	{
		bool console = false;
		bool network_test = true;
		std::string layout_path;
		int layout_width = 1902;
		bool width_given = false;
		int layout_repeats = 1;
		capture_options capture;
		bool layout_verbose = false;
		int layout_dump = 0;
		bool layout_dump_json = false;
		std::string eval_url;
		// --then: steps an --eval: run takes once each page settles: "click:<link text>", "back", "forward" ...
		std::vector<std::string> eval_steps;
		std::string startup_url;
	};

	std::vector<std::string> command_line_tokens(const std::string_view command_line)
	{
		std::vector<std::string> result;
		// Split at spaces alone: an address's commas, and -mcp-allow's, are its own.
		for (const auto token : core::split(command_line, true, [](const char c) { return c == ' ' || c == '\t'; }))
			result.emplace_back(core::unquote(token));
		return result;
	}

	std::string read_file_string(const core::file_path& path)
	{
		auto data = platform::blob_from_file(path);
		if (data.empty()) return {};
		return {reinterpret_cast<const char*>(data.data()), data.size()};
	}

	// "caf%C3%A9" -> "café". Links percent-encode a fragment, but ids and names
	// are written out literally.
	std::string percent_decode(const std::string_view text)
	{
		const auto hex = [](const char c) -> int
		{
			if (c >= '0' && c <= '9') return c - '0';
			if (c >= 'a' && c <= 'f') return c - 'a' + 10;
			if (c >= 'A' && c <= 'F') return c - 'A' + 10;
			return -1;
		};

		std::string result;
		result.reserve(text.size());
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (text[i] == '%' && i + 2 < text.size())
			{
				const int hi = hex(text[i + 1]);
				const int lo = hex(text[i + 2]);
				if (hi >= 0 && lo >= 0)
				{
					result.push_back(static_cast<char>(hi * 16 + lo));
					i += 2;
					continue;
				}
			}
			result.push_back(text[i]);
		}
		return result;
	}

	// Splits "page#name" into the document and the fragment that points into it.
	std::pair<std::string, std::string> split_fragment(const std::string& url)
	{
		const auto hash = url.find('#');
		if (hash == std::string::npos) return {url, {}};
		return {url.substr(0, hash), url.substr(hash + 1)};
	}

	// The address of a page fetched from `asked` that came from `landed`, where the server's redirects led: a
	// redirect to a place with no fragment keeps the one asked for, as HTTP has it. Nothing landed, nothing moved.
	std::string redirected_url(const std::string& asked, const std::string& landed)
	{
		const auto [document, fragment] = split_fragment(asked);
		if (landed.empty() || landed == document) return asked;
		if (fragment.empty() || landed.contains('#')) return landed;
		return landed + "#" + fragment;
	}

	bool is_web_url(const std::string_view url)
	{
		return (url.size() >= 7 && nicmp(url.data(), "http://", 7) == 0) ||
		       (url.size() >= 8 && nicmp(url.data(), "https://", 8) == 0);
	}

	// Where needle is in text, ignoring ASCII case; npos where it is not.
	size_t find_ignoring_case(const std::string_view text, const std::string_view needle)
	{
		if (needle.size() > text.size()) return std::string_view::npos;
		for (size_t i = 0; i + needle.size() <= text.size(); ++i)
			if (nicmp(text.data() + i, needle.data(), needle.size()) == 0) return i;
		return std::string_view::npos;
	}

	// The pages Potato knows before any is visited: the address bar suggests them, and the Bookmarks menu opens them.
	struct bookmark
	{
		std::string_view name;
		std::string_view url;
	};

	constexpr bookmark bookmarks[] = {
		// clang-format off
		{"Google", "https://www.google.com/"},
		{"Wikipedia", "https://en.wikipedia.org/wiki/Main_Page"},
		{"BBC News", "https://www.bbc.com/news"},
		{"Hacker News", "https://news.ycombinator.com/"},
		{"GitHub", "https://github.com/"},
		{"Stack Overflow", "https://stackoverflow.com/"},
		{"Reddit", "https://www.reddit.com/"},
		{"Diffractor", "https://diffractor.com/"},
		// clang-format on
	};

	// What the address bar suggests for what was typed: the pages visited, the latest first, and then the bookmarks,
	// each whose address holds the text, ignoring case - eight at most, none twice. With nothing typed, all of them.
	std::vector<std::string> suggest_urls(const std::vector<std::string>& visited, const std::string_view text)
	{
		constexpr size_t max_results = 8;
		std::vector<std::string> result;
		std::set<std::string> seen;
		const auto add = [&](const std::string_view value)
		{
			if (result.size() < max_results &&
			    (text.empty() || find_ignoring_case(value, text) != std::string_view::npos) &&
			    seen.insert(std::string(value)).second)
				result.emplace_back(value);
		};

		for (const auto& url : visited) add(url);
		for (const auto& b : bookmarks) add(b.url);
		return result;
	}

	// The address bar's suggestions, with the text that matched marked: a chosen one is opened as it is, and Enter
	// on none opens what was typed, as the address reads it.
	class url_provider final : public ui::completion_provider
	{
	public:
		// The pages visited, the latest first, taken as each keystroke asks.
		std::function<std::vector<std::string>()> visited;
		std::function<void(const std::string& text)> open;

		ui::completion_job prepare(const ui::completion_query& q) override
		{
			return [text = q.text, pages = visited ? visited() : std::vector<std::string>{}]
			{
				ui::completion_results results;
				for (auto& url : suggest_urls(pages, text))
				{
					ui::completion_item item;
					if (const auto at = find_ignoring_case(url, text); !text.empty() && at != std::string_view::npos)
						item.text_spans.push_back({static_cast<uint32_t>(at), static_cast<uint32_t>(text.size())});
					item.edit_text = url;
					item.text = std::move(url);
					results.items.push_back(std::move(item));
				}
				return results;
			};
		}

		void commit(const ui::completion_query& q, const ui::completion_item* item) override
		{
			if (open) open(item ? item->text : q.text);
		}
	};

	// A leading slash is a switch on Windows, and the root of a path everywhere else
	bool is_switch(const std::string_view arg)
	{
		return arg.starts_with('-') || (arg.starts_with('/') && core::windows_path_semantics);
	}

	// True when two URLs name the same document, whatever their fragments. A
	// local path is compared as a path: its separators and case depend on how
	// it was typed or resolved, and case tells files apart only where the file
	// system says so.
	bool same_document(std::string_view a, std::string_view b)
	{
		a = a.substr(0, a.find('#'));
		b = b.substr(0, b.find('#'));
		if (is_web_url(a) || is_web_url(b)) return a == b;
		if (a.size() != b.size()) return false;

		const auto fold = [](const char c)
		{
			if (c == '\\') return '/';
			return core::case_insensitive_path_identity ? static_cast<char>(std::tolower(static_cast<unsigned char>(c)))
			                                            : c;
		};
		for (size_t i = 0; i < a.size(); ++i)
			if (fold(a[i]) != fold(b[i])) return false;
		return true;
	}

	// RFC 3986 scheme followed by ':'. "c:" is a drive letter and "host:8080" a
	// port, neither a scheme.
	bool has_scheme(const std::string_view text)
	{
		const auto colon = text.find(':');
		if (colon == std::string_view::npos || colon < 2) return false;
		if (!std::isalpha(static_cast<unsigned char>(text[0]))) return false;

		for (size_t i = 1; i < colon; ++i)
		{
			const auto c = static_cast<unsigned char>(text[i]);
			if (!std::isalnum(c) && c != '+' && c != '-' && c != '.') return false;
		}

		const auto rest = text.substr(colon + 1);
		const auto port = rest.substr(0, rest.find('/'));
		const bool is_port = !port.empty() &&
		                     std::all_of(port.begin(), port.end(), [](const char c) { return c >= '0' && c <= '9'; });
		return !is_port;
	}

	std::string html_escape(const std::string_view text)
	{
		std::string result;
		result.reserve(text.size());
		for (const auto c : text)
		{
			switch (c)
			{
			case '&': result += "&amp;"; break;
			case '<': result += "&lt;"; break;
			case '>': result += "&gt;"; break;
			case '"': result += "&quot;"; break;
			default: result.push_back(c); break;
			}
		}
		return result;
	}

	// "text/plain; charset=utf-8" names plain text, whatever its parameters.
	bool is_plain_text(const std::string_view content_type)
	{
		auto media = content_type.substr(0, content_type.find(';'));
		while (!media.empty() && media.back() == ' ') media.remove_suffix(1);
		while (!media.empty() && media.front() == ' ') media.remove_prefix(1);
		return is_equal(media, "text/plain");
	}

	// A text file is shown as it is: its markup characters are escaped rather
	// than parsed, and its line breaks kept.
	std::string plain_text_page(const std::string_view bytes, const std::string_view content_type)
	{
		return "<html><body><pre style=\"white-space:pre-wrap\">" + html_escape(decode_to_utf8(bytes, content_type)) +
		       "</pre></body></html>";
	}

	ui::command_ptr make_command(std::string_view text, std::function<void()> invoke = {})
	{
		auto result = std::make_shared<ui::command>();
		result->text = text;
		// The name without the menu's marked letter
		result->toolbar_text = ui::parse_mnemonic(text).text;
		result->tooltip_text = result->toolbar_text;
		result->invoke = std::move(invoke);
		return result;
	}

	// An item of the main menu, named by id where an agent or a test runs it: its symbol, and the keys that do the same
	// where no accelerator of its own binds them; dimmed, it says why, which the drawn menu shows beside it as the
	// pointer rests on it.
	ui::command_ptr menu_item(std::string_view id, std::string_view text, const icon_index icon,
	                          std::function<void()> invoke, std::string keys = {},
	                          const std::string_view disabled_reason = {})
	{
		auto result = make_command(text, std::move(invoke));
		result->id = id;
		result->icon = icon;
		result->accelerator_text = std::move(keys);
		if (!disabled_reason.empty())
		{
			result->enable = false;
			result->disabled_reason = disabled_reason;
		}
		return result;
	}

	// Its items are made as it opens, so they are what holds then.
	ui::command_ptr menu_of(std::string_view id, std::string_view text, const icon_index icon,
	                        std::function<std::vector<ui::command_ptr>()> items)
	{
		auto result = make_command(text);
		result->id = id;
		result->icon = icon;
		result->menu = std::move(items);
		return result;
	}

	// An address or a title as a menu shows it: an address without its scheme, and either cut short in the middle, which
	// keeps what tells two apart - a page's file name, a title's site.
	std::string menu_text(std::string_view text)
	{
		constexpr size_t longest = 60;
		for (const auto scheme : {std::string_view("https://"), std::string_view("http://")})
			if (text.starts_with(scheme)) text.remove_prefix(scheme.size());
		if (text.size() <= longest) return ui::escape_mnemonic(text);
		// Not inside a UTF-8 sequence at either end of the cut.
		const auto is_continuation = [&text](const size_t i)
		{
			return i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80;
		};
		auto head = longest / 3;
		while (head > 0 && is_continuation(head)) --head;
		auto tail = text.size() - (longest - head - 1);
		while (is_continuation(tail)) ++tail;
		return ui::escape_mnemonic(std::string(text.substr(0, head)) + "\xE2\x80\xA6" + std::string(text.substr(tail)));
	}
	// ── Page element ──────────────────────────────────────────────────────
	// The document remains a normal libwebvis view_host. It is an element for
	// layout, presentation and the wheel; the app hands it the pointer and keys.
	class page_element final : public ui::element, public view_host
	{
		std::shared_ptr<document> _doc;
		std::function<void(const std::string&)> _on_open;
		std::function<void(const std::string&)> _on_title;
		std::function<void()> _request_invalidate;
		std::function<void(platform::cursor)> _set_cursor;
		std::function<void(const std::string&)> _on_diagnostic;
		std::function<void(const std::string&, const std::string&)> _on_resource_started;
		std::function<void(const std::string&, const std::string&, bool)> _on_resource_finished;
		std::function<void(int, int)> _on_find;

		// width the document was laid out at; 0 forces a new layout
		int _last_layout_width = 0;
		// viewport width that layout was made for
		int _last_viewport_w = 0;
		int _layout_pass = 0;
		// Fragment of the URL on screen. It is re-applied after every layout, so
		// a late stylesheet or image cannot push its target out of view, and is
		// dropped as soon as the reader scrolls for themselves.
		std::string _anchor;
		// Where a page reached through the history was scrolled to when it was left; re-applied after every layout
		// like the fragment, until the reader scrolls. -1 for none.
		int _restore_scroll = -1;
		// Scrolling state.
		// current scroll offset (document pixels)
		int _scroll_y = 0;
		// total laid-out document height
		int _content_height = 0;
		// last-known viewport height
		int _viewport_h = 0;
		bool _dragging_thumb = false;
		// mouse-y minus thumb-top at drag start
		int _drag_offset = 0;
		// Page zoom: how many window pixels a CSS pixel takes. The page is laid out the zoom times narrower than the
		// window and drawn the zoom times larger, as a browser zooms; everything kept here is in CSS pixels.
		double _zoom = 1.0;
		// Find in page: what is looked for, where each match lies, and which of them is current.
		std::string _find_query;
		std::vector<std::vector<position>> _matches;
		int _match = -1;

		static constexpr int base_scrollbar_width = 24;
		int _scrollbar_width = base_scrollbar_width;
		static constexpr int k_wheel_step = 60;
		static constexpr int k_line_step = 40;

		void invalidate_now() const
		{
			if (_request_invalidate) _request_invalidate();
		}

		// Width of the document layout area (viewport minus scrollbar gutter
		// when one is needed). Pass 0 if unknown.
		int doc_width(const int viewport_w) const
		{
			const auto gutter = static_cast<int>(std::ceil(_scrollbar_width / _zoom));
			return viewport_w > gutter ? viewport_w - gutter : viewport_w;
		}

		// A point in the window, in CSS pixels from the page's corner.
		core::pointi css_point(const core::pointi loc) const
		{
			const auto local = loc - bounds.top_left();
			return {static_cast<int>(std::floor(local.x / _zoom)), static_cast<int>(std::floor(local.y / _zoom))};
		}

		// A box of the document, where the window shows it.
		core::recti window_rect(const position& box, const core::pointi page_origin) const
		{
			const auto edge = [this](const int v)
			{
				return static_cast<int>(std::lround(v * _zoom));
			};
			return {page_origin.x + edge(box.x), page_origin.y + edge(box.y - _scroll_y),
			        page_origin.x + edge(box.right()), page_origin.y + edge(box.bottom() - _scroll_y)};
		}

		bool needs_scrollbar() const { return _content_height > _viewport_h && _viewport_h > 0; }

		core::recti scrollbar_track_rect(const core::recti& client) const
		{
			return {client.right - _scrollbar_width, client.top, client.right, client.bottom};
		}

		core::recti scrollbar_thumb_rect(const core::recti& client) const
		{
			const auto track = scrollbar_track_rect(client);
			if (_content_height <= 0 || _viewport_h <= 0) return track;
			const int track_h = track.height();
			int thumb_h = std::max(20, mul_div(track_h, _viewport_h, _content_height));
			thumb_h = std::min(thumb_h, track_h);
			const int max_scroll = std::max(0, _content_height - _viewport_h);
			const int thumb_y = max_scroll == 0 ? track.top
			                                    : track.top + mul_div(track_h - thumb_h, _scroll_y, max_scroll);
			return {track.left, thumb_y, track.right, thumb_y + thumb_h};
		}

		static int mul_div(const int a, const int b, const int c)
		{
			return c == 0 ? 0 : static_cast<int>(static_cast<int64_t>(a) * b / c);
		}

		void clamp_scroll()
		{
			const int max_scroll = std::max(0, _content_height - _viewport_h);
			_scroll_y = std::clamp(_scroll_y, 0, max_scroll);
		}

		void scroll_to(const int y)
		{
			const int old = _scroll_y;
			_scroll_y = y;
			clamp_scroll();
			if (_scroll_y != old) invalidate_now();
		}

		// Scrolling the reader asked for: the fragment stops holding the view.
		void user_scroll_to(const int y)
		{
			_anchor.clear();
			_restore_scroll = -1;
			scroll_to(y);
		}

		// Positions are only known once the document has been laid out, so this
		// is a no-op until then and do_layout applies it.
		void apply_anchor()
		{
			if (!_doc || _last_layout_width == 0) return;
			if (_restore_scroll >= 0)
			{
				scroll_to(_restore_scroll);
				return;
			}
			if (_anchor.empty()) return;
			int y = _doc->anchor_top(_anchor);
			if (y < 0)
			{
				// Links percent-encode a fragment; ids are written out literally.
				const auto decoded = percent_decode(_anchor);
				if (decoded != _anchor) y = _doc->anchor_top(decoded);
			}
			if (y < 0 && icmp(_anchor, "top") == 0) y = 0;
			if (y >= 0) scroll_to(y);
		}

		// Map a CSS cursor name to a platform cursor shape.
		static platform::cursor map_cursor(const std::string& css)
		{
			if (css == "pointer") return platform::cursor::link;
			if (css == "text") return platform::cursor::text_select;
			if (css == "ew-resize" || css == "col-resize" || css == "w-resize" || css == "e-resize")
				return platform::cursor::left_right;
			if (css == "ns-resize" || css == "row-resize" || css == "n-resize" || css == "s-resize")
				return platform::cursor::up_down;
			return platform::cursor::normal;
		}

		// Layout needs no draw context, so it can run without a window. The window's pixels are given; the page is
		// laid out in CSS pixels, the zoom times fewer.
		void do_layout(const int window_w, const int window_h)
		{
			if (!_doc) return;
			const auto avail_w = std::max(1, static_cast<int>(window_w / _zoom));
			_viewport_h = std::max(1, static_cast<int>(window_h / _zoom));
			// A page taller than the viewport is laid out narrower than it, to
			// leave room for the scrollbar, so the layout is cached against the
			// viewport width it was made for rather than its own width; keyed on
			// its own width, every paint laid the whole document out twice.
			if (_last_layout_width != 0 && _last_viewport_w == avail_w) return;

			int layout_w = avail_w;
			_doc->client_pos(position(0, 0, layout_w, _viewport_h));
			_doc->render(layout_w);
			_content_height = _doc->height();

			if (_content_height > _viewport_h)
			{
				layout_w = doc_width(avail_w);
				_doc->client_pos(position(0, 0, layout_w, _viewport_h));
				_doc->render(layout_w);
				_content_height = _doc->height();
			}

			_last_layout_width = layout_w;
			_last_viewport_w = avail_w;
			clamp_scroll();
			++_layout_pass;
			diagnostic(std::format("Layout {}: viewport={}x{}, document={}x{}", _layout_pass, avail_w, _viewport_h,
			                       _doc->width(), _doc->height()));
			_doc->diagnose_layout();
			// The words moved, so the matches did.
			if (!_find_query.empty())
			{
				refind();
				if (_match < 0 && !_matches.empty()) _match = 0;
				report_find();
			}
			apply_anchor();
		}

		void refind()
		{
			_matches = _doc && !_find_query.empty() ? _doc->find_text(_find_query)
			                                        : std::vector<std::vector<position>>{};
			if (_match >= static_cast<int>(_matches.size())) _match = static_cast<int>(_matches.size()) - 1;
		}

		void report_find() const
		{
			if (_on_find) _on_find(_match, static_cast<int>(_matches.size()));
		}

		// The current match in view: a third of the way down where it is out of it.
		void show_match()
		{
			if (_match < 0 || _match >= static_cast<int>(_matches.size())) return;
			const auto& boxes = _matches[static_cast<size_t>(_match)];
			const auto top = boxes.front().y;
			const auto bottom = boxes.back().bottom();
			if (top < _scroll_y || bottom > _scroll_y + _viewport_h) user_scroll_to(top - _viewport_h / 3);
		}

		void report_redraw(const position::vector& boxes)
		{
			if (!boxes.empty() || _doc) invalidate_now();
		}

	public:
		page_element() : ui::element(ui::flex_item::grow | ui::flex_item::stretch) { padding(0); }

		void set_callbacks(std::function<void()> invalidate_callback,
		                   std::function<void(platform::cursor)> cursor_callback)
		{
			_request_invalidate = std::move(invalidate_callback);
			_set_cursor = std::move(cursor_callback);
		}

		void set_on_open(std::function<void(const std::string&)> callback) { _on_open = std::move(callback); }
		void set_on_title(std::function<void(const std::string&)> callback) { _on_title = std::move(callback); }
		void set_on_diagnostic(std::function<void(const std::string&)> callback)
		{
			_on_diagnostic = std::move(callback);
		}
		void set_on_resource_started(std::function<void(const std::string&, const std::string&)> callback)
		{
			_on_resource_started = std::move(callback);
		}
		void set_on_resource_finished(std::function<void(const std::string&, const std::string&, bool)> callback)
		{
			_on_resource_finished = std::move(callback);
		}
		// Told the current match and how many there are each time they change, as the find bar counts them.
		void set_on_find(std::function<void(int current, int count)> callback) { _on_find = std::move(callback); }

		// restore_scroll is where a page reached through the history was left, -1 for the top or the fragment.
		void load_html(const std::string& url, const std::string& html, const std::string& content_type = {},
		               const std::string& anchor = {}, const int restore_scroll = -1)
		{
			_last_layout_width = 0;
			_scroll_y = 0;
			_content_height = 0;
			_anchor = anchor;
			_restore_scroll = restore_scroll;
			// What was found was on the page before; the query is looked for again once this one is laid out.
			_matches.clear();
			_match = -1;
			report_find();
			_doc.reset();
			if (_on_title) _on_title({});
			if (!html.empty()) _doc = document::create_from_bytes(*this, url, html, content_type);
			invalidate_now();
		}

		bool has_document() const { return _doc != nullptr; }
		document* doc() const { return _doc.get(); }
		int scroll_position() const { return _scroll_y; }
		int content_height() const { return _content_height; }
		int viewport_height() const { return _viewport_h; }
		// The width the page was last laid out at, in CSS pixels.
		int layout_width() const { return _last_layout_width; }

		// Clicks the first link whose text contains `text`, through the pointer, as a reader would: scrolled into
		// view, pressed and released at its first word. False when the page has no such link. For --eval: steps.
		bool click_link(const std::string& text)
		{
			if (!_doc) return false;
			const auto box = _doc->link_box(text);
			if (box.width <= 0) return false;
			user_scroll_to(box.y - std::max(0, _viewport_h / 3));
			const auto at = window_rect(box, bounds.top_left()).center();
			pointer_move(at);
			pointer_down(at, {});
			pointer_up(at, {});
			return true;
		}

		// Page zoom, 1 for 100%: the page is laid out again at the new width.
		double zoom() const { return _zoom; }
		void zoom(const double z)
		{
			if (z <= 0.0 || z == _zoom) return;
			_zoom = z;
			_last_layout_width = 0;
			invalidate_now();
		}

		// Find in page: every match of query lit, the first at or after the top of the view the current one and in
		// view; nothing for no query.
		void find(const std::string& query)
		{
			_find_query = query;
			_match = -1;
			refind();
			for (size_t i = 0; i < _matches.size(); ++i)
			{
				if (_matches[i].front().bottom() > _scroll_y)
				{
					_match = static_cast<int>(i);
					break;
				}
			}
			if (_match < 0 && !_matches.empty()) _match = 0;
			show_match();
			report_find();
			invalidate_now();
		}

		// The next match, or the one before, round from one end to the other.
		void find_step(const bool forward)
		{
			const auto count = static_cast<int>(_matches.size());
			if (count == 0) return;
			_match = _match < 0 ? (forward ? 0 : count - 1) : (_match + (forward ? 1 : count - 1)) % count;
			show_match();
			report_find();
			invalidate_now();
		}

		const std::string& find_query() const { return _find_query; }
		int current_match() const { return _match; }
		const std::vector<std::vector<position>>& matches() const { return _matches; }

		// Scrolls as the wheel or the keys would. For --eval: steps.
		void scroll_by_reader(const int y) { user_scroll_to(y); }

		void scroll_to_anchor(const std::string& anchor)
		{
			_anchor = anchor;
			_restore_scroll = -1;
			if (_anchor.empty()) scroll_to(0);
			else apply_anchor();
		}

		// Moving through the history within one page returns to where the reader was.
		void scroll_to_position(const int y)
		{
			_anchor.clear();
			_restore_scroll = y;
			apply_anchor();
		}

		// A wheel turned over the document scrolls it, and is taken only when
		// the document moved, so a turn past either end repaints nothing.
		bool wheel(const core::pointi loc, const core::pointi element_offset, const int delta) override
		{
			if (!_doc || !bounds.offset(element_offset).contains(loc)) return false;
			const int old = _scroll_y;
			// delta is multiples of 120; positive = up.
			user_scroll_to(_scroll_y - (delta * k_wheel_step) / 120);
			return _scroll_y != old;
		}

		bool key_down(const platform::key key, const platform::key_state keys)
		{
			// The page takes the focus when clicked, so it answers the usual
			// scrolling keys.
			if (!_doc) return false;
			const int page = std::max(40, _viewport_h - 40);
			const bool shift = keys.shift;
			// clang-format off
			if (key == platform::key::up) { user_scroll_to(_scroll_y - k_line_step); return true; }
			if (key == platform::key::down) { user_scroll_to(_scroll_y + k_line_step); return true; }
			if (key == platform::key::page_up) { user_scroll_to(_scroll_y - page); return true; }
			if (key == platform::key::page_down) { user_scroll_to(_scroll_y + page); return true; }
			if (key == platform::key::space) { user_scroll_to(_scroll_y + (shift ? -page : page)); return true; }
			if (key == platform::key::home) { user_scroll_to(0); return true; }
			if (key == platform::key::end) { user_scroll_to(_content_height); return true; }
			// clang-format on
			return false;
		}

		void pointer_move(const core::pointi loc)
		{
			const auto local = loc - bounds.top_left();
			const auto client = core::recti(bounds.extent());
			const auto track = scrollbar_track_rect(client);
			const bool has_sb = needs_scrollbar();
			if (_dragging_thumb && has_sb)
			{
				const auto thumb = scrollbar_thumb_rect(client);
				const int max_scroll = std::max(0, _content_height - _viewport_h);
				const int span = std::max(1, track.height() - thumb.height());
				user_scroll_to(mul_div(local.y - track.top - _drag_offset, max_scroll, span));
				if (_set_cursor) _set_cursor(platform::cursor::normal);
				return;
			}
			if (has_sb && track.contains(local))
			{
				if (_set_cursor) _set_cursor(platform::cursor::normal);
				return;
			}
			if (!_doc) return;
			const auto css = css_point(loc);
			position::vector redraw_boxes;
			const bool changed = _doc->on_mouse_over(css.x, css.y + _scroll_y, css.x, css.y, redraw_boxes);
			if (_set_cursor) _set_cursor(map_cursor(_doc->cursor()));
			if (changed) report_redraw(redraw_boxes);
		}

		void pointer_down(const core::pointi loc, const platform::key_state keys)
		{
			const auto local = loc - bounds.top_left();
			const auto client = core::recti(bounds.extent());
			const auto track = scrollbar_track_rect(client);
			const auto thumb = scrollbar_thumb_rect(client);
			if (_doc && needs_scrollbar() && track.contains(local))
			{
				_anchor.clear();
				if (thumb.contains(local))
				{
					_dragging_thumb = true;
					_drag_offset = local.y - thumb.top;
				}
				else
				{
					// Page up / page down on track click.
					const int delta = std::max(40, _viewport_h - 20);
					user_scroll_to(local.y < thumb.top ? _scroll_y - delta : _scroll_y + delta);
				}
				return;
			}
			if (!_doc) return;
			const auto css = css_point(loc);
			position::vector redraw_boxes;
			if (_doc->on_lbutton_down(css.x, css.y + _scroll_y, css.x, css.y, redraw_boxes))
				report_redraw(redraw_boxes);
			(void)keys;
		}

		void pointer_up(const core::pointi loc, const platform::key_state keys)
		{
			if (_dragging_thumb)
			{
				_dragging_thumb = false;
				return;
			}
			if (!_doc) return;
			const auto css = css_point(loc);
			position::vector redraw_boxes;
			if (_doc->on_lbutton_up(css.x, css.y + _scroll_y, css.x, css.y, redraw_boxes)) report_redraw(redraw_boxes);
			(void)keys;
		}

		void pointer_leave()
		{
			_dragging_thumb = false;
			if (_doc)
			{
				position::vector redraw_boxes;
				if (_doc->on_mouse_leave(redraw_boxes)) report_redraw(redraw_boxes);
			}
			if (_set_cursor) _set_cursor(platform::cursor::normal);
		}
		// ── ui::element ──
		core::sizei measure(render::measure_context&, int width_limit) const override { return {width_limit, 1}; }

		void layout(render::measure_context& mc, const core::recti bounds_in) override
		{
			bounds = bounds_in;
			_scrollbar_width = core::round(base_scrollbar_width * mc.scale_factor);
			do_layout(bounds.width(), bounds.height());
		}

		void render(render::draw_context& dc, const core::pointi element_offset) const override
		{
			const auto page = bounds.offset(element_offset);
			dc.draw_rect(page, core::color(core::rgb(255, 255, 255)));
			if (!_doc) return;

			auto* self = const_cast<page_element*>(this);
			self->do_layout(page.width(), page.height());
			const int layout_w = self->_last_layout_width;
			const position client_pos(0, 0, layout_w, self->_viewport_h);
			_doc->client_pos(client_pos);
			potato_device_context device(dc, page.top_left(), _zoom);
			renderer renderer(device, client_pos);
			// Draw document translated by -scroll_y. The clip is in the same
			// (translated) space as the positions element::draw tests against.
			const position clip(0, 0, layout_w, self->_viewport_h);
			{
				render::scoped_clip scoped(dc, page);
				_doc->draw(renderer, 0, -self->_scroll_y, &clip);

				// Find in page: every match lit over its words, the current one in orange, as a browser shows them.
				for (size_t i = 0; i < _matches.size(); ++i)
				{
					const auto fill = static_cast<int>(i) == _match ? core::color(core::rgb(255, 150, 50), 0.6f)
					                                                : core::color(core::rgb(255, 230, 0), 0.4f);
					for (const auto& box : _matches[i])
					{
						const auto lit = window_rect(box, page.top_left());
						if (lit.bottom >= page.top && lit.top <= page.bottom) dc.draw_rect(lit, fill);
					}
				}
			}
			// A restyle the pointer caused can lay the page out again as it is drawn.
			self->_content_height = _doc->height();

			// Scrollbar overlay.
			if (needs_scrollbar())
			{
				const auto track = scrollbar_track_rect(page);
				const auto thumb = scrollbar_thumb_rect(page);
				dc.draw_rect(track, core::color(core::rgb(240, 240, 240)));
				dc.draw_rect(thumb, core::color(core::rgb(180, 180, 180)));
			}
		}

		// ── view_host ──
		void layout() override
		{
			_last_layout_width = 0;
			invalidate_now();
		}

		void open(const std::string& url) override
		{
			if (_on_open) _on_open(url);
		}

		void invalidate() override { invalidate_now(); }

		void diagnostic(const std::string& message) override
		{
			if (_on_diagnostic) _on_diagnostic(message);
		}

		void title_changed(const std::string& title) override
		{
			if (_on_title) _on_title(title);
		}

		void resource_started(const std::string& type, const std::string& url) override
		{
			if (_on_resource_started) _on_resource_started(type, url);
		}

		void resource_finished(const std::string& type, const std::string& url, const bool success) override
		{
			if (_on_resource_finished) _on_resource_finished(type, url, success);
		}
	};

	int run_layout(const std::string& path, int width, int height, int repeats, bool verbose, int dump_depth,
	               bool dump_json);
	int run_self_test(bool network);

	// The find bar's ground: the title bar's colour, so it reads as part of the bar, under what it holds at its end - the
	// box, how many matches there are and which is current, and the buttons to the one before, the next and to close it.
	class find_bar_element final : public ui::elements
	{
	public:
		find_bar_element(ui::edit_ptr box, std::unique_ptr<ui::text_element> count, ui::toolbar_ptr tools)
		{
			padding(0);
			margin(0);
			flex_container.direction = ui::flex_direction::row;
			flex_container.wrap = ui::flex_wrap::no_wrap;
			flex_container.justify = ui::flex_justify::end;
			flex_container.align_items = ui::flex_align::center;
			flex_container.gap = {8, 8};
			flex_container.padding = {8, 4};
			add(std::move(box));
			add(std::move(count));
			add(std::move(tools));
		}

		// What it holds, where the constructor put it.
		ui::edit& box() const { return static_cast<ui::edit&>(*_children[0]); }
		ui::text_element& count() const { return static_cast<ui::text_element&>(*_children[1]); }

		void render(render::draw_context& dc, const core::pointi element_offset) const override
		{
			const auto saved = dc.colors;
			dc.colors.background = ui::style::colors.toolbar_background;
			dc.colors.foreground = ui::style::colors.view_text;
			dc.colors.selected = ui::style::colors.view_selected_background;
			dc.draw_rect(bounds.offset(element_offset),
			             core::color(ui::style::colors.toolbar_background, dc.colors.alpha));
			ui::elements::render(dc, element_offset);
			dc.colors = saved;
		}
	};

	// What the browser's window shows - the title bar and the toolbars and address box it holds, the find bar and the
	// page - which the browser keeps and reaches as it needs them. potato_app's first base, so all of it is made before
	// the shell and outlives the shell's tree, which holds only browser_content laying these out: the shell's window and
	// a test's window alike refer to them while they last. The title bar refers to the toolbars and the address box's
	// edit, made before it here so they outlive it.
	struct browser_parts
	{
		// The title bar's history and main menu sit beside the address.
		ui::toolbar_ptr _navigation;
		ui::toolbar_ptr _back_bar;
		ui::toolbar_ptr _caption_bar;
		// The main menu's button, "...".
		ui::toolbar_ptr _menu_bar;
		// The address bar: a box with completions, which holds its edit.
		ui::completion_box_ptr _address_box;
		std::unique_ptr<ui::title_bar> _title_bar;
		// Find in page: the bar under the title bar, shown while finding.
		std::unique_ptr<find_bar_element> _find_bar;
		std::unique_ptr<page_element> _page;
	};

	// The window's content: the title bar over the find bar over the page, in a column, as the browser keeps them.
	class browser_content final : public ui::element
	{
		const browser_parts& _parts;
		ui::flex_container_layout _column;

		std::array<ui::element*, 3> parts() const
		{
			return {_parts._title_bar.get(), _parts._find_bar.get(), _parts._page.get()};
		}

	public:
		explicit browser_content(const browser_parts& parts) : _parts(parts)
		{
			padding(0);
			_column.direction = ui::flex_direction::column;
			_column.wrap = ui::flex_wrap::no_wrap;
			_column.align_items = ui::flex_align::stretch;
		}

		core::sizei measure(render::measure_context& mc, const int width_limit) const override
		{
			return ui::calc_flex_layout(parts(), mc, {width_limit, -1}, _column).extent;
		}

		void layout(render::measure_context& mc, const core::recti bounds_in) override
		{
			bounds = bounds_in;
			ui::layout_flex_elements(parts(), mc, bounds, _column);
		}

		void tooltip(ui::hover_bubble& hover, const core::pointi loc, const core::pointi element_offset) const override
		{
			for (auto* const part : parts())
				if (part->is_visible() && part->bounds.offset(element_offset).contains(loc))
					part->tooltip(hover, loc, element_offset);
		}

		void hover(ui::interaction_context& ic) override
		{
			for (auto* const part : parts()) part->hover(ic);
		}

		void dispatch_event(const ui::element_event& event) override
		{
			for (auto* const part : parts()) part->dispatch_event(event);
		}

		void visit_children(core::function_ref<void(ui::element&)> visit) const override
		{
			for (auto* const part : parts()) visit(*part);
		}
	};

	// ── Browser application ──────────────────────────────────────────────
	// A heading of a page, as the page_text tool lists it
	struct page_heading
	{
		int level = 0;
		std::string text;
		std::string id;
	};

	bool is_block_tag(const std::string_view tag)
	{
		return tag == "p" || tag == "div" || tag == "li" || tag == "tr" || tag == "blockquote" || tag == "pre" ||
		       tag == "section" || tag == "article" || tag == "header" || tag == "footer" || tag == "nav" ||
		       tag == "main" || tag == "hr" || tag == "br" || tag == "dt" || tag == "dd" || tag == "h1" ||
		       tag == "h2" || tag == "h3" || tag == "h4" || tag == "h5" || tag == "h6";
	}

	int heading_level(const std::string_view tag)
	{
		return tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' ? tag[1] - '0' : 0;
	}

	// A page's visible text - scripts, styles and hidden elements left out, a line a block - and its headings
	struct visible_text
	{
		std::string text;
		std::vector<page_heading> headings;

		explicit visible_text(const webvis::element* root)
		{
			walk(root);
			while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
		}

	private:
		void line_break()
		{
			while (!text.empty() && text.back() == ' ') text.pop_back();
			if (!text.empty() && text.back() != '\n') text += '\n';
		}

		void space()
		{
			if (!text.empty() && text.back() != ' ' && text.back() != '\n') text += ' ';
		}

		void word(const std::string_view w)
		{
			if (w.empty()) return;
			space();
			text += w;
		}

		void walk(const webvis::element* el)
		{
			if (!el || el->skip()) return;
			const auto kind = el->type();
			if (kind == el_script || kind == el_style || kind == el_comment || kind == el_title) return;
			if (!el->is_text_node() && el->get_display() == display_none) return;
			if (kind == el_text) return word(el->text());
			if (kind == el_space) return space();
			const auto& tag = el->get_tag_name();
			if (kind == el_break || tag == "br") return line_break();
			const bool block = is_block_tag(tag);
			if (block) line_break();
			if (const int level = heading_level(tag); level > 0)
			{
				auto heading = el->get_text();
				while (!heading.empty() && (heading.back() == ' ' || heading.back() == '\n')) heading.pop_back();
				if (!heading.empty()) headings.push_back({level, std::move(heading), std::string(el->get_attr("id"))});
			}
			const size_t n = el->get_children_count();
			for (size_t i = 0; i < n; ++i) walk(el->get_child(static_cast<int>(i)));
			if (block) line_break();
		}
	};

	class potato_app final : browser_parts, public ui::shell
	{
		browser_options _options;
		std::vector<ui::command_ptr> _caption_commands;
		ui::command_tooltips _tooltips;
		// What the address bar suggests.
		std::shared_ptr<url_provider> _suggestions;
		ui::command_ptr _back_command;
		ui::command_ptr _forward_command;
		ui::command_ptr _refresh_command;
		ui::command_ptr _home_command;
		ui::command_ptr _menu_command;

		bool _finding = false;
		// The page's zoom, as one of zoom_levels, and whether the window fills its screen.
		static constexpr std::array zoom_levels{25,  33,  50,  67,  75,  80,  90,  100, 110,
		                                        125, 150, 175, 200, 250, 300, 400, 500};
		static constexpr size_t usual_zoom = 7;
		size_t _zoom = usual_zoom;
		bool _full_screen = false;

		// Async HTTP session and the URL of the most recently loaded page.
		platform::async_http_session_ptr _http;
		platform::async_http_request_ptr _pending;
		std::string _current_url;
		uint64_t _load_token = 0;
		// Simple in-memory navigation history: each page, where it was scrolled to when it was left, and its title, which
		// the History menu names it by.
		struct history_entry
		{
			std::string url;
			int scroll_y = -1;
			std::string title;
		};
		std::vector<history_entry> _history;
		size_t _history_pos = 0;
		// Where the page being loaded is to be scrolled once laid out: a history entry's position, or -1.
		int _pending_restore = -1;
		std::string _page_title;
		// The page renamed the title bar, which is laid out again once the window is idle.
		bool _title_changed = false;

		std::string _eval_url;
		size_t _eval_step = 0;
		bool _eval_page_loaded = false;
		int _eval_pending_resources = 0;
		int _eval_failed_resources = 0;
		std::chrono::steady_clock::time_point _eval_started = std::chrono::steady_clock::now();
		std::chrono::steady_clock::time_point _eval_last_activity = _eval_started;

		bool can_go_back() const { return _history_pos > 0; }
		bool can_go_forward() const { return _history_pos + 1 < _history.size(); }

		void eval_log(const std::string& message)
		{
			if (_eval_url.empty()) return;
			_eval_last_activity = std::chrono::steady_clock::now();
			const auto elapsed =
				std::chrono::duration_cast<std::chrono::milliseconds>(_eval_last_activity - _eval_started).count();
			platform::write_stdout(std::format("[{:6} ms] {}\n", elapsed, message));
		}

		// Back and Forward, in the title bar and in its compact form, which a narrow window shows: dimmed, each says why.
		void update_buttons()
		{
			if (!_navigation) return;
			_back_command->enable = can_go_back();
			_back_command->disabled_reason = can_go_back() ? std::string{} : "No page before this one";
			_forward_command->enable = can_go_forward();
			_forward_command->disabled_reason = can_go_forward() ? std::string{} : "No page after this one";
			_navigation->update_button_state(false, false);
			if (_back_bar) _back_bar->update_button_state(false, false);
		}

		void focus_address()
		{
			auto* const edit = address();
			if (!edit) return;
			edit->focus();
			edit->select_all();
		}

		// The address of the page on screen, back in the bar over whatever was typed there.
		void restore_address()
		{
			if (auto* const edit = address())
				edit->text(_current_url.empty() && !_history.empty() ? _history[_history_pos].url : _current_url);
		}

		void show_address(const std::string& url) const
		{
			if (auto* const edit = address()) edit->text(url);
		}

		// Whether the address bar, or the find bar's box, has the keyboard; and what the find bar looks for.
		bool address_focused() const
		{
			const auto* const edit = address();
			return edit && edit->has_focus();
		}

		bool find_focused() const
		{
			const auto* const edit = find_box();
			return edit && edit->has_focus();
		}

		std::string find_text() const { return _find_bar ? _find_bar->box().text() : std::string{}; }

		std::vector<std::string> visited_urls() const
		{
			std::vector<std::string> result;
			result.reserve(_history.size());
			for (auto it = _history.rbegin(); it != _history.rend(); ++it) result.push_back(it->url);
			return result;
		}

		core::file_path absolute_file_path(const std::string_view value) const
		{
			std::string path(value);
			if (path.starts_with("file://")) path = platform::resolve_url({}, path);
			const bool drive_path = path.size() >= 3 && std::isalpha(static_cast<unsigned char>(path[0])) &&
			                        path[1] == ':' && core::is_path_sep(path[2]);
			const bool rooted_path = !path.empty() && core::is_path_sep(path[0]);
			if (!drive_path && !rooted_path)
			{
				auto base = std::string(platform::current_directory().text());
				if (!base.empty() && !core::is_path_sep(base.back())) base.push_back(core::preferred_path_sep);
				path = base + path;
			}
			return core::file_path(path);
		}

		// What a person types into the address bar is not a reference relative
		// to the page on screen: "example.com" names a site, not a sibling of the
		// current document. Keep anything with a scheme or that names a local
		// file, and treat the rest as a host name.
		static std::string typed_url(const std::string_view text, const potato_app& app)
		{
			const auto first = text.find_first_not_of(" \t\r\n");
			if (first == std::string_view::npos) return {};
			const auto last = text.find_last_not_of(" \t\r\n");
			std::string url(text.substr(first, last - first + 1));

			if (has_scheme(url))
			{
				const auto colon = url.find(':');
				for (size_t i = 0; i < colon; ++i)
					url[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(url[i])));
				return url;
			}

			const bool drive_path = url.size() >= 2 && std::isalpha(static_cast<unsigned char>(url[0])) &&
			                        url[1] == ':';
			if (drive_path || core::is_path_sep(url[0])) return url;

			// A path relative to the working directory, as on a command line.
			if (const auto local = app.absolute_file_path(url); platform::exists(local)) return local.str();
			return "https://" + url;
		}

		void open_local_file(const core::file_path& path)
		{
			if (!path.is_empty() && platform::exists(path)) navigate(path.str());
		}

		void choose_local_file()
		{
			std::vector<core::file_path> paths;
			const std::vector<platform::file_dialog_filter> filters = {
				{"Web pages (*.htm, *.html)", "*.htm;*.html;*.xhtml"},
				{"Text files (*.txt)", "*.txt"},
				{"All files (*.*)", "*.*"},
			};
			if (platform::prompt_for_open_paths(nullptr, paths, filters, false, "Open HTML file") && !paths.empty())
				open_local_file(paths.front());
		}

		// History: Back and Forward, then the pages visited, the latest first, each once and named by its title.
		std::vector<ui::command_ptr> history_menu()
		{
			constexpr size_t most_shown = 10;
			const auto alt = [](const platform::key k)
			{
				return platform::format_keyboard_accelerator({{k, platform::keyboard_accelerator_t::alt}});
			};

			std::vector<ui::command_ptr> result{
				menu_item("history_back", "&Back", icon_index::back, [this] { go_back(); }, alt(platform::key::left),
			              can_go_back() ? std::string_view{} : "No page before this one"),
				menu_item("history_forward", "&Forward", icon_index::forward, [this] { go_forward(); },
			              alt(platform::key::right), can_go_forward() ? std::string_view{} : "No page after this one"),
			};

			std::set<std::string> listed;
			for (auto it = _history.rbegin(); it != _history.rend() && listed.size() < most_shown; ++it)
			{
				if (!listed.insert(it->url).second) continue;
				if (listed.size() == 1) result.push_back(nullptr);
				result.push_back(menu_item({}, menu_text(it->title.empty() ? it->url : it->title), icon_index::app,
				                           [this, url = it->url] { navigate(url, false); }));
			}
			return result;
		}

		std::vector<ui::command_ptr> bookmarks_menu()
		{
			std::vector<ui::command_ptr> result;
			for (const auto& b : bookmarks)
				result.push_back(menu_item({}, ui::escape_mnemonic(b.name), icon_index::app,
				                           [this, url = std::string(b.url)] { navigate(url, false); }));
			return result;
		}

		// The text Potato edits is the address and what is looked for in the page, so the Edit row works whichever of
		// those boxes has the keyboard, with its own Cut, Copy and Paste.
		ui::command_ptr edit_row() const
		{
			ui::edit* const address_edit = address();
			ui::edit* const find_edit = find_box();
			ui::edit* const box = address_edit && address_edit->has_focus() ? address_edit
			                      : find_edit && find_edit->has_focus()     ? find_edit
			                                                                : nullptr;
			const auto own = box ? box->context_commands({-1, -1}) : std::vector<ui::command_ptr>{};
			const auto& words = platform::text();

			const auto button = [&](const std::string_view id, const std::string_view name, const icon_index icon,
			                        const std::string_view word, const platform::key key)
			{
				const auto found = std::ranges::find_if(own, [word](const ui::command_ptr& c)
				{ return c && c->text == word; });
				const auto usable = found != own.end() && (*found)->enable;
				auto result = make_command(name, usable ? (*found)->invoke : std::function<void()>{});
				result->id = id;
				result->icon = icon;
				result->enable = usable;
				// The box's own keys, which it takes itself: shown, not bound.
				result->accelerator_text = platform::format_keyboard_accelerator(
					{{key, platform::keyboard_accelerator_t::primary}});
				if (!usable) result->disabled_reason = box ? "Nothing is selected" : "No text box has the keyboard";
				return result;
			};

			auto row = std::make_shared<ui::command>();
			row->buttons = {button("cut", "Cut", icon_index::cut, words.menu_cut.sv(), platform::key::x),
			                button("copy", "Copy", icon_index::copy, words.menu_copy.sv(), platform::key::c),
			                button("paste", "Paste", icon_index::paste, words.menu_paste.sv(), platform::key::v)};
			return row;
		}

		// ── Zoom ──
		int zoom_percent() const { return zoom_levels[_zoom]; }

		void set_zoom(const size_t level)
		{
			_zoom = std::min(level, zoom_levels.size() - 1);
			if (_page) _page->zoom(zoom_percent() / 100.0);
		}

		void zoom_in() { set_zoom(_zoom + 1); }
		void zoom_out() { set_zoom(_zoom > 0 ? _zoom - 1 : 0); }

		// The Zoom row, as Chrome's: smaller, the zoom as it is - which puts it back to 100% - larger, and full screen,
		// each named for what it does whatever it shows: reset_zoom at any zoom, full_screen in it or out of it.
		ui::command_ptr zoom_row()
		{
			constexpr auto ctrl = platform::keyboard_accelerator_t::primary;
			const auto cell = [](const std::string_view id, const std::string_view name, const icon_index icon,
			                     std::function<void()> invoke, std::vector<platform::keyboard_accelerator_t> keys,
			                     const std::string_view why)
			{
				auto result = menu_item(id, name, icon, std::move(invoke), {}, why);
				// Its first keys alone, as Chrome names them, rather than every key that does the same.
				result->accelerator_text = platform::format_keyboard_accelerator({keys.front()});
				result->accelerators = std::move(keys);
				return result;
			};

			auto smaller = cell("zoom_out", "Zoom out", icon_index::zoom_out, [this] { zoom_out(); },
			                    {{platform::key::minus, ctrl}, {platform::key::numpad_subtract, ctrl}},
			                    _zoom == 0 ? "The page is as small as it goes" : std::string_view{});
			auto usual = cell("reset_zoom", std::format("{}%", zoom_percent()), icon_index::none,
			                  [this] { set_zoom(usual_zoom); }, {{platform::key::d0, ctrl}}, {});
			usual->tooltip_text = "Reset zoom";
			auto larger = cell("zoom_in", "Zoom in", icon_index::zoom_in, [this] { zoom_in(); },
			                   {{platform::key::equal, ctrl},
			                    {platform::key::equal, ctrl | platform::keyboard_accelerator_t::shift},
			                    {platform::key::numpad_add, ctrl}},
			                   _zoom + 1 == zoom_levels.size() ? "The page is as large as it goes"
			                                                   : std::string_view{});
			auto screen = cell("full_screen", _full_screen ? "Exit full screen" : "Full screen",
			                   _full_screen ? icon_index::exit_full : icon_index::full_screen,
			                   [this] { set_full_screen(!_full_screen); }, {{platform::key::f11, 0}}, {});

			auto row = std::make_shared<ui::command>();
			row->buttons = {std::move(smaller), std::move(usual), std::move(larger), std::move(screen)};
			return row;
		}

		// ── Full screen ──
		// The page fills the screen: the window does, and its title bar gives the page its room. F11, or the Zoom
		// row's button, puts it back.
		void set_full_screen(const bool full)
		{
			if (_full_screen == full) return;
			_full_screen = full;
			if (_title_bar) _title_bar->is_visible(!full);
			window().full_screen(full);
			window().layout();
		}

		// ── Find in page ──
		// Ctrl+F: the find bar under the title bar, its box given the keyboard with what it holds selected, and what
		// it holds looked for again.
		void open_find()
		{
			if (!_find_bar) return;
			if (!_finding)
			{
				_finding = true;
				_find_bar->is_visible(true);
				frame().layout();
			}
			auto& box = _find_bar->box();
			box.focus();
			box.select_all();
			if (_page) _page->find(box.text());
		}

		// Escape, or the bar's close button: the bar goes, the matches are no longer lit, and the page has the
		// keyboard.
		void close_find()
		{
			if (!_finding) return;
			_finding = false;
			if (_page) _page->find({});
			_find_bar->is_visible(false);
			frame().layout();
			frame().focus();
		}

		// F3 and Enter: the next match, Shift with them the one before; with the bar closed, it opens with what was
		// looked for last.
		void find_step(const bool forward)
		{
			if (!_finding) open_find();
			else if (_page) _page->find_step(forward);
		}

		// How many matches there are and which is current, as the bar shows it: "3/17".
		void show_find_count(const int current, const int count)
		{
			if (!_find_bar) return;
			const auto query = _find_bar->box().text();
			_find_bar->count().text(query.empty() ? std::string{}
			                                      : std::format("{}/{}", count > 0 ? current + 1 : 0, count));
			frame().invalidate();
		}

		// The main menu under "...", as a press on the button opens it: Alt+F, as Edge and Chrome take it - or from
		// the window's top right corner, where the title bar is not shown.
		void open_main_menu()
		{
			if (_menu_bar && _menu_bar->open_menu(_menu_command)) return;
			auto& f = frame();
			const auto top_right = f.client_to_screen({f.client_extent().cx, 0});
			track_menu(f, {top_right.x - 1, top_right.y, top_right.x, top_right.y + 1}, main_menu());
		}

		ui::element_ptr build_ui()
		{
			// ── Toolbar ──
			// key() takes Chrome's keys for these, which their tooltips name.
			const auto key_text = [](const platform::key key, const uint32_t state)
			{
				return platform::format_keyboard_accelerator({{key, state}});
			};
			constexpr auto alt = platform::keyboard_accelerator_t::alt;
			_back_command = make_command("Back", [this] { go_back(); });
			_back_command->icon = icon_index::back;
			_back_command->toolbar_text.clear();
			_back_command->accelerator_text = key_text(platform::key::left, alt);
			_forward_command = make_command("Forward", [this] { go_forward(); });
			_forward_command->icon = icon_index::forward;
			_forward_command->toolbar_text.clear();
			_forward_command->accelerator_text = key_text(platform::key::right, alt);
			_refresh_command = make_command("Refresh", [this] { reload(); });
			_refresh_command->icon = icon_index::refresh;
			_refresh_command->toolbar_text.clear();
			_refresh_command->accelerator_text = key_text(platform::key::f5, 0);
			// The start page, as About Potato opens it.
			_home_command = make_command("Home", [this] { navigate("res://test.htm", false); });
			_home_command->icon = icon_index::home;
			_home_command->toolbar_text.clear();
			// Settings and more: the main menu, behind "...", as Chrome's and Edge's are.
			_menu_command = make_command("Settings and more");
			_menu_command->icon = icon_index::more;
			_menu_command->toolbar_text.clear();
			_menu_command->tooltip_text = platform::alt_activates_menu_bar ? "Settings and more (Alt+F)"
			                                                               : "Settings and more";
			_menu_command->menu = [this]
			{
				return main_menu();
			};
			// The main menu is the title bar's rather than a menu bar's, so it is added to the shell's commands, whose
			// accelerators the shell tries each key on before key() - from the address bar and the find box too, which
			// pass on the keys they have no use for.
			commands().add_menus({_menu_command});

			// The history shrinks to Back alone as the window narrows.
			ui::toolbar_styles toolbar_style;
			toolbar_style.button_extent = {30, 40};
			_navigation = ui::make_toolbar(toolbar_style,
			                               {_back_command, _forward_command, _refresh_command, _home_command});
			_back_bar = ui::make_toolbar(toolbar_style, {_back_command});
			ui::toolbar_styles caption_style;
			caption_style.button_extent = {40, 40};
			_caption_commands = ui::make_caption_commands(window(), [this] { window().close(); });
			_caption_bar = ui::make_toolbar(caption_style, _caption_commands);
			_menu_bar = ui::make_toolbar(caption_style, {_menu_command});

			// The address bar suggests the pages visited and the bookmarks as it is typed in. The arrows choose one, and
			// Enter opens it, or else what was typed; Escape puts the page's address back. Either hands the keyboard
			// back to the page, and the shortcuts the box has no use for - Ctrl+O - reach key().
			_suggestions = std::make_shared<url_provider>();
			_suggestions->visited = [this]
			{
				return visited_urls();
			};
			_suggestions->open = [this](const std::string& text)
			{
				navigate_typed(text);
			};

			ui::completion_box::options address_options;
			address_options.cue = "Address";
			address_options.preview_on_arrow = false;
			address_options.auto_select_first = false;
			address_options.select_all_on_focus = true;
			address_options.rows_shown = 8;
			address_options.min_popup_width = 0;
			address_options.no_results_message.clear();
			_address_box = ui::completion_box::make(address_options,
			                                        {[this](const ui::completion_box::end_reason reason)
			{
				if (reason == ui::completion_box::end_reason::focus_lost) return;
				if (reason == ui::completion_box::end_reason::cancelled) restore_address();
				frame().focus();
			}});
			_address_box->default_provider(_suggestions);
			_address_box->edit()->text("about:blank");

			ui::title_bar_parts parts;
			parts.leading = _navigation.get();
			parts.leading_compact = _back_bar.get();
			parts.menu = _menu_bar.get();
			parts.caption = _caption_bar.get();
			_title_bar = ui::make_title_bar(window(), parts, icon_index::app, "Potato", _address_box->edit(),
			                                _menu_command);

			// ── Find in page ──
			// Under the title bar while finding, as Chrome's find box is: what is looked for, how many matches and
			// which is current, and the buttons to the one before, the next and to close it. The keys the box has no
			// use for - F3, Ctrl+F, Alt+F - reach key().
			ui::edit_styles find_styles;
			find_styles.cue = "Find in page";
			find_styles.forwards_unhandled_keys = true;
			auto find_box = ui::text_input({}, [this](const std::string& text)
			{
				if (_page) _page->find(text);
			}, find_styles);
			find_box->flex.basis = 280;
			auto find_count = ui::label({});
			find_count->flex.basis = 64;
			const auto find_button = [](const std::string_view name, const icon_index icon,
			                            const platform::keyboard_accelerator_t keys, std::function<void()> invoke)
			{
				auto result = make_command(name, std::move(invoke));
				result->icon = icon;
				result->toolbar_text.clear();
				// key() takes these keys; the tooltip names them.
				result->accelerator_text = platform::format_keyboard_accelerator({keys});
				return result;
			};
			ui::toolbar_styles find_style;
			find_style.button_extent = {30, 30};
			auto find_tools = ui::make_toolbar(find_style,
			                                   {find_button("Previous match", icon_index::previous,
			                                                {platform::key::f3,
			                                                 platform::keyboard_accelerator_t::shift},
			                                                [this] { find_step(false); }),
			                                    find_button("Next match", icon_index::next, {platform::key::f3, 0},
			                                                [this] { find_step(true); }),
			                                    find_button("Close find bar", icon_index::close,
			                                                {platform::key::escape, 0}, [this] { close_find(); })});
			_find_bar = std::make_unique<find_bar_element>(std::move(find_box), std::move(find_count),
			                                               std::move(find_tools));
			_find_bar->is_visible(false);

			// ── Content ──
			_page = std::make_unique<page_element>();
			_page->set_callbacks([this] { frame().invalidate(); },
			                     [this](const platform::cursor c) { frame().set_cursor(c); });
			_page->set_on_open([this](const std::string& url) { navigate(url); });
			_page->set_on_title([this](const std::string& title) { show_title(title); });
			_page->set_on_diagnostic([this](const std::string& message) { eval_log(message); });
			_page->set_on_resource_started([this](const std::string& type, const std::string& url)
			{
				++_eval_pending_resources;
				eval_log(std::format("{} request: {}", type, url));
			});
			_page->set_on_resource_finished([this](const std::string& type, const std::string& url, const bool success)
			{
				_eval_pending_resources = std::max(0, _eval_pending_resources - 1);
				if (!success) ++_eval_failed_resources;
				eval_log(std::format("{} {}: {}", type, success ? "loaded" : "failed", url));
			});
			_page->set_on_find([this](const int current, const int count) { show_find_count(current, count); });
			_page->zoom(zoom_percent() / 100.0);

			const browser_parts& shown = *this;
			return std::make_unique<browser_content>(shown);
		}

		// --eval: with --png: draws the whole window - its title bar and the page - into a PNG as the run ends.
		void capture_window()
		{
			const auto& path = _options.capture.png_path;
			auto* const shown = content();
			if (path.empty() || !shown) return;
			const core::sizei extent{_options.width_given ? _options.layout_width : 1280,
			                         _options.capture.height > 0 ? _options.capture.height : 900};
			const auto picture = ui::render_to_surface(*shown, extent, core::color(core::rgb(255, 255, 255)));
			const bool written = picture && write_png_file(path, *picture);
			eval_log(written ? std::format("Window captured {}x{} to {}", extent.cx, extent.cy, path)
			                 : std::format("Window capture failed: {}", path));
		}

		// The page's title names the window, for the taskbar and the window switcher, the title bar, and the page's entry in
		// the history.
		void show_title(const std::string& title)
		{
			if (title == _page_title) return;
			_page_title = title;
			if (!title.empty() && _history_pos < _history.size() &&
			    same_document(_history[_history_pos].url, _current_url))
				_history[_history_pos].title = title;
			if (!_eval_url.empty() && !title.empty()) eval_log(std::format("Title: {}", title));
			window().title(title.empty() ? std::string("Potato") : title + " - Potato");
			if (_title_bar)
			{
				// The bar shares its row with the address, so a long title is cut short.
				constexpr size_t longest = 48;
				auto name = title.empty() ? std::string("Potato") : title;
				if (name.size() > longest)
				{
					name.resize(longest);
					// Not inside a UTF-8 sequence.
					while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80) name.pop_back();
					if (!name.empty()) name.pop_back();
					name += "\xE2\x80\xA6";
				}
				_title_bar->name(icon_index::app, name);
				_title_changed = true;
			}
		}

		// Shows why `url` could not be displayed, so the address bar never names
		// something other than what the content area shows. The error page is
		// what the navigation ends in, so --eval stops after its quiet period
		// instead of waiting out the 60-second cap and reporting a timeout.
		void show_error(const std::string& url, const std::string_view title, const std::string_view detail)
		{
			_current_url = url;
			// In the start page's colours; only the detail is kept to a readable width, as a long address has nowhere
			// to break.
			std::string html = "<html><head><title>" + html_escape(title) +
			                   "</title><style>body{font-family:\"Segoe UI\",Arial,sans-serif;margin:64px 48px;"
			                   "color:#333;line-height:1.5}h1{font-size:1.6em;font-weight:600;color:#6b3410;"
			                   "margin:0 0 8px}.address{color:#666}.detail{max-width:720px;white-space:pre-wrap}"
			                   "</style></head><body><h1>" +
			                   html_escape(title) + "</h1><p class=\"address\">" + html_escape(url) + "</p>";
			if (!detail.empty()) html += "<p class=\"detail\">" + html_escape(detail) + "</p>";
			html += "</body></html>";
			_page->load_html(url, html);
			_eval_page_loaded = true;
		}

		void load(const std::string& url)
		{
			if (!_page) return;
			eval_log(std::format("Navigation started: {}", url));
			_eval_page_loaded = false;
			// What the page before was still loading is not this page's.
			_eval_pending_resources = 0;
			// Cancel any in-flight request for the previous navigation.
			if (_pending)
			{
				_pending->cancel();
				_pending.reset();
			}
			++_load_token;

			const auto [doc_url, fragment] = split_fragment(url);
			if (doc_url == "res://test.htm" || doc_url == "about:blank")
			{
				_current_url = url;
				_page->load_html(doc_url, std::string(platform::embedded_resource_text("test.htm")), {}, fragment,
				                 take_restore());
				// Loaded synchronously, like a local file; without this --eval of the
				// built-in page waited out its 60-second cap.
				_eval_page_loaded = true;
				return;
			}

			if (!is_web_url(doc_url))
			{
				// A folder may itself contain '#', so the whole string is tried as a
				// path before its tail is read as a fragment.
				const std::pair<std::string, std::string> candidates[] = {{url, {}}, {doc_url, fragment}};
				for (const auto& [candidate, anchor] : candidates)
				{
					if (candidate.empty()) continue;
					const auto local_path = absolute_file_path(candidate);
					if (platform::is_directory(local_path))
					{
						show_error(url, "Cannot open a folder", {});
						return;
					}
					if (!platform::exists(local_path)) continue;

					const auto path = local_path.str();
					_current_url = url;
					auto bytes = read_file_string(local_path);
					if (path.size() >= 4 && is_equal(std::string_view(path).substr(path.size() - 4), ".txt"))
						_page->load_html(path, plain_text_page(bytes, {}), "text/html; charset=utf-8", anchor,
						                 take_restore());
					else _page->load_html(path, bytes, "text/html", anchor, take_restore());
					_eval_page_loaded = true;
					return;
				}
			}

			if (is_web_url(doc_url))
			{
				// An agent's session reaches the network only where its user allows it.
				if (const auto& session = agent();
				    session && !session->is_console() && !session->options().allow.network)
				{
					show_error(url, "The network is not allowed",
					           "This agent session opens local files and Potato's own pages: -mcp-allow:network lets "
					           "it open web pages.");
					return;
				}
				if (!_http) _http = platform::create_async_http_session("potato/1.0");
				if (!_http)
				{
					show_error(url, "Failed to load",
					           "No HTTP session could be opened on this system, so web pages cannot be fetched. Local "
					           "files still open.");
					return;
				}

				const uint64_t token = _load_token;
				auto body = std::make_shared<std::string>();
				auto type = std::make_shared<std::string>();
				// Written on the session's worker before the body, read once the completion reaches the UI thread.
				auto landed = std::make_shared<std::string>();
				// The session calls back on its workers, which hand each answer to the UI thread, where it reaches the
				// browser only while the browser is there.
				auto headers = _scope.guard(
					[this, url](const int status, const std::string& content_type, const uint64_t content_length)
				{
					eval_log(std::format("Navigation headers: HTTP {}, type={}, length={}: {}", status, content_type,
					                     content_length, url));
				});
				auto finished = _scope.guard([this, url, token](const std::string& where, const std::string& page,
				                                                const std::string& page_type, const std::string& error)
				{ on_download_complete(token, url, where, page, page_type, error); });
				platform::async_http_callbacks cb;
				cb.on_url = [landed](std::string where)
				{
					*landed = std::move(where);
				};
				cb.on_headers =
					[headers, type](const int status, std::string content_type, const uint64_t content_length)
				{
					platform::run_ui(
						[headers, type, status, content_type = std::move(content_type), content_length]() mutable
					{
						*type = content_type;
						headers(status, content_type, content_length);
					});
				};
				cb.on_data = [body](const uint8_t* data, const size_t size)
				{
					body->append(reinterpret_cast<const char*>(data), size);
				};
				cb.on_complete = [finished, body, type, landed, url]
				{
					platform::run_ui([finished, body, type, landed, url]() mutable
					{ finished(redirected_url(url, *landed), *body, *type, std::string{}); });
				};
				cb.on_error = [finished, url](std::string error)
				{
					platform::run_ui([finished, url, error = std::move(error)]() mutable
					{ finished(url, std::string{}, std::string{}, error); });
				};

				// The fragment is for the browser, never the server.
				_pending = _http->get(doc_url, std::move(cb));
				if (!_pending) show_error(url, "Failed to load", "The request could not be started.");
				return;
			}

			if (has_scheme(url))
				show_error(url, "Cannot open this address", "Potato opens http, https and local files.");
			else show_error(url, "File not found", {});
		}

		// `url` is where the page came from, which a redirect makes other than the address `asked` for.
		void on_download_complete(const uint64_t token, const std::string& asked, const std::string& url,
		                          const std::string& body, const std::string& content_type, const std::string& error)
		{
			// Stale response (newer navigation issued).
			if (token != _load_token) return;
			_pending.reset();
			if (!_page) return;
			if (!error.empty() || body.empty())
			{
				eval_log(std::format("Navigation failed: {}: {}", url, error.empty() ? "empty response" : error));
				show_error(url, "Failed to load", error.empty() ? std::string("(empty response)") : error);
				return;
			}

			// The page's address from here on: its links resolve against it, and the address bar and the history
			// entry name it, so going back to the entry or reloading it asks for the page where it now is.
			if (url != asked)
			{
				eval_log(std::format("Navigation redirected: {}", url));
				show_address(url);
				if (_history_pos < _history.size() && _history[_history_pos].url == asked)
					_history[_history_pos].url = url;
			}

			_current_url = url;
			eval_log(std::format("Navigation downloaded: {} bytes: {}", body.size(), url));
			const auto [doc_url, fragment] = split_fragment(url);
			if (is_plain_text(content_type))
				_page->load_html(doc_url, plain_text_page(body, content_type), "text/html; charset=utf-8", fragment,
				                 take_restore());
			else _page->load_html(doc_url, body, content_type, fragment, take_restore());
			_eval_page_loaded = true;
		}
		// Where the page now loading is to be scrolled, once: a history entry's place or a reload's.
		int take_restore()
		{
			const int y = _pending_restore;
			_pending_restore = -1;
			return y;
		}

		// The current entry keeps where the reader had scrolled, for coming back to it.
		void remember_scroll()
		{
			if (_page && _page->has_document() && _history_pos < _history.size())
				_history[_history_pos].scroll_y = _page->scroll_position();
		}

		// Shows a history entry. A fragment of the document already on screen
		// only scrolls; anything else loads. Moving through history between
		// entries of one document scrolls too, the way following its links did.
		// scroll_y is where a page reached through the history was left, or -1.
		void show(const std::string& url, const bool traversal, const int scroll_y = -1)
		{
			show_address(url);
			const bool in_page = _page && _page->has_document() && !_pending && (traversal || url.contains('#')) &&
			                     same_document(url, _current_url);
			if (in_page)
			{
				_current_url = url;
				if (traversal && scroll_y >= 0) _page->scroll_to_position(scroll_y);
				else _page->scroll_to_anchor(split_fragment(url).second);
			}
			else
			{
				_pending_restore = traversal ? scroll_y : -1;
				load(url);
			}
			update_buttons();
		}

		// Follows a link or opens a URL the browser itself chose. A link from a
		// document arrives already resolved; resolving again is harmless.
		void navigate(const std::string& url, const bool relative_to_page = true)
		{
			std::string target = url;
			if (relative_to_page && !_current_url.empty())
			{
				auto resolved = platform::resolve_url(_current_url, url);
				if (!resolved.empty()) target = std::move(resolved);
			}
			remember_scroll();
			// Truncate forward history when navigating from the middle.
			if (_history_pos + 1 < _history.size()) _history.resize(_history_pos + 1);
			if (_history.empty() || _history.back().url != target)
			{
				_history.push_back({target});
				_history_pos = _history.size() - 1;
			}
			show(target, false);
		}

		// What the address bar hands over on Enter.
		void navigate_typed(const std::string& text)
		{
			const auto url = typed_url(text, *this);
			if (url.empty())
			{
				if (!_history.empty()) show_address(_history[_history_pos].url);
				return;
			}
			navigate(url, false);
		}

		// Loads the current entry again without touching the history around it.
		void reload()
		{
			if (_history.empty()) return;
			const auto url = _history[_history_pos].url;
			show_address(url);
			// A reload keeps the reader's place, as a browser's does.
			_pending_restore = _page ? _page->scroll_position() : -1;
			load(url);
		}

		void go_back()
		{
			if (!can_go_back()) return;
			remember_scroll();
			--_history_pos;
			show(_history[_history_pos].url, true, _history[_history_pos].scroll_y);
		}

		void go_forward()
		{
			if (!can_go_forward()) return;
			remember_scroll();
			++_history_pos;
			show(_history[_history_pos].url, true, _history[_history_pos].scroll_y);
		}

		void open_dropped_files(platform::clipboard_data& data)
		{
			if (data.has_drop_files())
			{
				const auto path = data.first_path();
				if (!path.is_empty()) open_local_file(path);
			}
		}

		void parse_options(const std::string_view command_line)
		{
			_options = {};
			const auto tokens = command_line_tokens(command_line);
			for (size_t i = 0; i < tokens.size(); ++i)
			{
				const auto& p = tokens[i];
				if (p == "/test" || p == "--test" || p == "-test")
				{
					_options.console = true;
					_options.network_test = true;
				}
				else if (p == "/test-offline" || p == "--test-offline" || p == "-test-offline")
				{
					_options.console = true;
					_options.network_test = false;
				}
				else if (p.starts_with("/layout:") || p.starts_with("--layout:"))
				{
					_options.console = true;
					_options.layout_path = p.substr(p.find(':') + 1);
				}
				else if (p == "--layout" && i + 1 < tokens.size())
				{
					_options.console = true;
					_options.layout_path = tokens[++i];
				}
				else if (p.starts_with("--render:"))
				{
					_options.console = true;
					_options.capture.source = p.substr(p.find(':') + 1);
				}
				else if (p.starts_with("--png:")) _options.capture.png_path = p.substr(p.find(':') + 1);
				else if (p.starts_with("--height:")) _options.capture.height = safe_stoi(p.substr(p.find(':') + 1), 0);
				else if (p.starts_with("--preview:"))
					_options.capture.preview_width = safe_stoi(p.substr(p.find(':') + 1), 0);
				else if (p == "--verbose" || p == "-v") _options.layout_verbose = true;
				else if (p.starts_with("--width:"))
				{
					_options.layout_width = safe_stoi(p.substr(p.find(':') + 1), 1902);
					_options.width_given = true;
				}
				else if (p.starts_with("--repeat:")) _options.layout_repeats = safe_stoi(p.substr(p.find(':') + 1), 1);
				else if (p == "--dump") _options.layout_dump = 64;
				else if (p.starts_with("--dump:")) _options.layout_dump = safe_stoi(p.substr(p.find(':') + 1), 64);
				else if (p == "--dump-json") _options.layout_dump_json = true;
				else if (p.starts_with("/eval:") || p.starts_with("--eval:"))
				{
					_options.eval_url = p.substr(p.find(':') + 1);
				}
				else if (p.starts_with("--then:")) _options.eval_steps.push_back(p.substr(p.find(':') + 1));
				// What follows an agent's -tool: call is the tool's own name=value arguments.
				else if (p.starts_with("-tool:") || p.starts_with("--tool:") || p.starts_with("/tool:")) break;
				else if (!is_switch(p) && _options.startup_url.empty()) _options.startup_url = p;
			}
			if (!_options.layout_path.empty()) _options.console = true;
		}

	public:
		potato_app() : shell(window_options())
		{
			// The address box is dark with white text, like the bars round it, rather than the system's field.
			auto palette = ui::style::colors;
			palette.edit_background = ui::style::dark_edit_background;
			palette.edit_text = ui::style::dark_edit_text;
			ui::style::set_palette(palette);
		}

		~potato_app() override = default;

		// Settings and more: what Potato does, in the order Chrome's menu has it.
		std::vector<ui::command_ptr> main_menu()
		{
			auto open = menu_item("open_file", "&Open file...", icon_index::open, [this] { choose_local_file(); });
			open->accelerators.push_back({platform::key::o, platform::keyboard_accelerator_t::primary});
			auto find = menu_item("find", "&Find...", icon_index::find, [this] { open_find(); });
			find->accelerators.push_back({platform::key::f, platform::keyboard_accelerator_t::primary});
			return {
				std::move(open),
				nullptr,
				menu_of("history", "&History", icon_index::history, [this] { return history_menu(); }),
				menu_of("bookmarks", "&Bookmarks", icon_index::bookmarks, [this] { return bookmarks_menu(); }),
				nullptr,
				edit_row(),
				nullptr,
				zoom_row(),
				nullptr,
				std::move(find),
				nullptr,
				menu_item("about_potato", "&About Potato", icon_index::about,
			              [this] { navigate("res://test.htm", false); }),
				menu_item("exit", "&Exit", icon_index::exit, [this] { window().close(); }),
			};
		}

		// The title bar's "..." button, the bar it is the button of, and the address bar and the box it is the edit of.
		const ui::command_ptr& menu_command() const { return _menu_command; }
		ui::toolbar* menu_bar() const { return _menu_bar.get(); }
		ui::edit* address() const { return _address_box ? _address_box->edit() : nullptr; }
		const ui::completion_box_ptr& address_box() const { return _address_box; }
		// The page, and what finding, zooming and full screen show of it, for the tests.
		page_element* page() const { return _page.get(); }
		bool finding() const { return _finding; }
		ui::edit* find_box() const { return _find_bar ? &_find_bar->box() : nullptr; }
		std::string find_count() const { return _find_bar ? _find_bar->count().text() : std::string{}; }
		bool full_screen() const { return _full_screen; }
		ui::title_bar* title_bar() const { return _title_bar.get(); }

		static ui::shell_options window_options()
		{
			ui::shell_options options;
			options.client_size = {1200, 800};
			options.minimum_client = {480, 240};
			options.gpu = true;
			options.colors = render::color_style{core::rgb(240, 240, 240), core::rgb(32, 32, 32),
			                                     core::rgb(220, 230, 245)};
			options.accepts_drops = true;
			// The title bar is drawn, as Diffractor's and ImageWalker's are.
			options.drawn_caption = true;
			return options;
		}

		bool pre_init() override
		{
			// libwebvis reaches the machine through this host, so it has to be in
			// place before anything creates a document — including the CLI modes.
			webvis::set_host(&g_host);
			return true;
		}

		bool parse_command_line(const std::string_view command_line) override
		{
			parse_options(command_line);
			// Evaluation runs are automated, so keep their window off the desktop.
			initial_options().offscreen = !_options.eval_url.empty();
			// An agent's session or a single tool call: libdesktop's agent mode.
			const bool console = serve_agent(command_line);
			if (agent()) add_agent_tools(*agent());
			return console || _options.console;
		}

		int run_console_mode() override
		{
			if (agent() && agent()->is_console()) return shell::run_console_mode();
			if (!_options.capture.source.empty())
			{
				auto capture = _options.capture;
				if (_options.width_given) capture.width = _options.layout_width;
				capture.verbose = _options.layout_verbose;
				return run_capture(g_host, capture);
			}
			if (!_options.layout_path.empty())
				return run_layout(_options.layout_path, _options.layout_width, 896, _options.layout_repeats,
				                  _options.layout_verbose, _options.layout_dump, _options.layout_dump_json);
			return run_self_test(_options.network_test);
		}

		ui::element_ptr make_content() override { return build_ui(); }

		bool start(std::string_view) override
		{
			// An agent's session reaches the network only where its user allows it, a page's stylesheets and pictures
			// as much as the page.
			if (!agent() || agent()->options().allow.network)
			{
				g_host.open_network("potato/1.0");
				_http = platform::create_async_http_session("potato/1.0");
			}
			_eval_url = _options.eval_url;
			_eval_started = std::chrono::steady_clock::now();
			_eval_last_activity = _eval_started;

			if (!_options.eval_url.empty())
			{
				eval_log(std::format("Evaluation started: {}", _options.eval_url));
				navigate_typed(_options.eval_url);
			}
			// A URL on the command line is read the way the address bar reads it.
			else if (!_options.startup_url.empty()) navigate_typed(_options.startup_url);
			else navigate("res://test.htm", false);
			update_buttons();
			return true;
		}

		// The keys the main menu's accelerators leave, which the shell tries first (build_ui adds the menu to its
		// commands).
		bool key(const platform::key key, const platform::key_state keys) override
		{
			const auto plain = !keys.control && !keys.alt && !keys.alt_graph;
			// Alt+F opens the main menu on Windows/Linux (as Edge and Chrome do), without stealing Option+F on macOS.
			if constexpr (platform::alt_activates_menu_bar)
			{
				if (key == platform::key::f && keys.alt && !keys.control && !keys.shift && !keys.alt_graph)
				{
					open_main_menu();
					return true;
				}
			}
			// Chrome's keys for the address bar: Ctrl+L, Alt+D and F6.
			if ((key == platform::key::l && keys.control && !keys.alt && !keys.shift) ||
			    (key == platform::key::d && keys.alt && !keys.control && !keys.shift) ||
			    (key == platform::key::f6 && plain))
			{
				focus_address();
				return true;
			}
			// And for the history and reloading, from the address bar and the find box too: Alt+Left, Alt+Right, F5 and
			// Ctrl+R.
			const auto alt_alone = keys.alt && !keys.control && !keys.shift && !keys.alt_graph;
			// clang-format off
			if (alt_alone && key == platform::key::left) { go_back(); return true; }
			if (alt_alone && key == platform::key::right) { go_forward(); return true; }
			// clang-format on
			if ((key == platform::key::f5 && plain) ||
			    (key == platform::key::r && keys.control && !keys.alt && !keys.shift))
			{
				reload();
				return true;
			}
			// Find in page: F3 and Enter in the find box step through the matches, Shift with them backwards, and
			// Escape closes the bar.
			if (key == platform::key::f3 && plain)
			{
				find_step(!keys.shift);
				return true;
			}
			if (_finding && find_focused() && key == platform::key::enter && plain)
			{
				find_step(!keys.shift);
				return true;
			}
			if (_finding && key == platform::key::escape && plain && !keys.shift && !address_focused())
			{
				close_find();
				return true;
			}
			// The keyboard's browser keys, which type nothing, wherever the keyboard is.
			// clang-format off
			if (key == platform::key::browser_back) { go_back(); return true; }
			if (key == platform::key::browser_forward) { go_forward(); return true; }
			if (key == platform::key::browser_refresh) { reload(); return true; }
			if (key == platform::key::browser_home) { navigate("res://test.htm", false); return true; }
			// clang-format on
			if (key == platform::key::browser_stop || key == platform::key::media_stop)
			{
				if (_pending)
				{
					_pending->cancel();
					_pending.reset();
				}
				return true;
			}
			if (address_focused() || find_focused()) return false;
			return _page && _page->key_down(key, keys);
		}

		ui::focus_mode focus_mode() const override
		{
			return address_focused() || find_focused() ? ui::focus_mode::text_edit : ui::focus_mode::view;
		}

		// The window's place is the one it has out of full screen.
		bool can_exit() override
		{
			set_full_screen(false);
			return shell::can_exit();
		}

		// The title bar fits the name to its room as it is laid out, and a page names itself as it is laid out or drawn,
		// which cannot lay the window out again, so that waits until the window is idle.
		void idle() override
		{
			if (!_title_changed) return;
			_title_changed = false;
			// Any control asks its window to lay the tree out again.
			if (auto* const edit = address()) edit->invalidate_layout();
		}

		// What an agent's screenshot waits for: the page and what it names, until they have come.
		std::vector<std::string> agent_busy() override
		{
			std::vector<std::string> result;
			if (_pending) result.emplace_back("loading the page");
			if (_eval_pending_resources > 0)
				result.push_back(
					std::format("loading {} of the page's stylesheets and pictures", _eval_pending_resources));
			return result;
		}

		core::mcp::server_info agent_info() override
		{
			return {.name = "Potato",
			        .version = "1.0.0",
			        .instructions =
			            "Potato is a lightweight HTML/CSS web browser built on its own libwebvis layout engine. "
			            "Use navigate to open local HTML/text files, res://test.htm, or web URLs (web URLs require "
			            "-mcp-allow:network). Use page_text to read visible text and headings, page_links to list "
			            "links, click_link to follow a link by text or href, page_scroll to scroll or jump to an "
			            "anchor, page_find to search in the page, page_inspect to inspect CSS layout boxes and "
			            "anomalies, and screenshot (with -mcp-allow:capture) to see rendered pages."};
		}

		std::vector<std::pair<std::string, std::string>> agent_help() override
		{
			return {
				{"overview",
			     "Browsing and inspecting HTML/CSS in Potato:\n"
			     "- navigate opens a local file, res://test.htm, or http(s) URL (network tier required for web URLs) "
			     "and waits for stylesheets and images to finish loading.\n"
			     "- page_text extracts visible rendered text (paginated by offset/max_chars) and document headings.\n"
			     "- page_links lists visible <a> links with text and resolved hrefs.\n"
			     "- click_link clicks a link by text (through the pointer) or follows a link by href.\n"
			     "- page_scroll scrolls by y, delta, fraction (0..1), anchor (#id), or top/bottom.\n"
			     "- page_find searches in the page and steps through matches.\n"
			     "- page_inspect reports layout stats, layout anomalies (overflow, negative boxes, unsized images) "
			     "and the box tree up to max_depth.\n"
			     "- command_run runs history_back, history_forward, zoom_in, zoom_out, reset_zoom, full_screen, etc."},
			};
		}

		void ensure_page_laid_out()
		{
			if (_page && _page->has_document() && _page->layout_width() == 0) frame().redraw_now();
		}

		core::mcp::tool_result make_agent_view_result(const bool settled = true)
		{
			core::json::writer json;
			json.object();
			auto text = agent_view(json, 20);
			json.boolean("settled", settled).end_object();
			return core::mcp::structured_result(std::move(text), json.str());
		}

		void add_navigation_agent_tools(ui::agent_host& host)
		{
			const auto ensure_laid_out = [this] { ensure_page_laid_out(); };
			const auto view_result = [this](const bool settled = true) { return make_agent_view_result(settled); };
			const auto network_allowed = [&host] { return host.is_console() || host.options().allow.network; };

			{
				core::mcp::tool t;
				t.name = "navigate";
				t.title = "Open a URL or local file";
				t.description =
					"Navigates to a local HTML/text file, res://test.htm, or an http(s) URL (web URLs require "
					"-mcp-allow:network), waits for the page and its stylesheets/images to settle, and returns the "
					"updated page state.";
				t.input_schema =
					R"json({"type":"object","properties":{"url":{"type":"string","minLength":1,"description":"URL, bare hostname, res://test.htm, or local file path"},"wait_s":{"type":"number","minimum":0,"maximum":60,"description":"Max seconds to wait for resources to load (default 20)"}},"required":["url"],"additionalProperties":false})json";
				t.annotations.open_world = true;
				t.handler = [this, &host, view_result, network_allowed](const core::mcp::call_ptr& call)
				{
					if (host.refused_while_modal(call)) return;
					const auto target = typed_url(call->text("url"), *this);
					if (target.empty()) return call->finish(core::mcp::tool_result::error("Give a URL or file path."));
					if (is_web_url(target) && !network_allowed())
					{
						return call->finish(core::mcp::tool_result::error(
							"Opening web URLs needs -mcp-allow:network (local files and res://test.htm need none)."));
					}
					const bool is_res = target.size() >= 6 && nicmp(target.data(), "res://", 6) == 0;
					if (!is_web_url(target) && !is_res)
					{
						std::string_view doc_part = target;
						if (const auto hash = doc_part.find('#'); hash != std::string_view::npos)
							doc_part = doc_part.substr(0, hash);
						const auto full_path = absolute_file_path(target);
						const auto doc_path = absolute_file_path(doc_part);
						if (platform::is_directory(full_path) || platform::is_directory(doc_path))
						{
							return call->finish(
								core::mcp::tool_result::error(std::format("Cannot open a folder: {}", target)));
						}
						if (!platform::exists(full_path) && !platform::exists(doc_path))
						{
							return call->finish(
								core::mcp::tool_result::error(std::format("File not found: {}", target)));
						}
					}
					navigate(target, false);
					host.answer_when(call, "navigate", [&host] { return host.settled(); }, 0.15,
					                 call->number("wait_s").value_or(20.0), false, [this, view_result](const bool met)
					{
						frame().redraw_now();
						return view_result(met);
					});
				};
				host.add(std::move(t), ui::agent_tier::read, true);
			}

			{
				core::mcp::tool t;
				t.name = "click_link";
				t.title = "Follow a link on the page";
				t.description =
					"Follows a link on the current page by its visible text (clicked through the pointer) or by its "
					"href (resolved URL or raw href), waits for navigation to settle, and returns the updated page "
					"state.";
				t.input_schema =
					R"json({"type":"object","properties":{"text":{"type":"string","description":"Visible link text substring to click"},"href":{"type":"string","description":"Exact or relative href to follow"},"wait_s":{"type":"number","minimum":0,"maximum":60,"description":"Max seconds to wait for navigation (default 20)"}},"additionalProperties":false})json";
				t.handler =
					[this, &host, ensure_laid_out, view_result, network_allowed](const core::mcp::call_ptr& call)
				{
					if (host.refused_while_modal(call)) return;
					ensure_laid_out();
					if (!_page || !_page->has_document())
						return call->finish(core::mcp::tool_result::error("No page is loaded."));
					const auto text = call->text("text");
					const auto href = call->text("href");
					if (text.empty() && href.empty())
						return call->finish(core::mcp::tool_result::error("Specify text or href to click."));

					if (!href.empty())
					{
						auto resolved = _current_url.empty() ? href : platform::resolve_url(_current_url, href);
						if (resolved.empty()) resolved = href;
						if (is_web_url(resolved) && !network_allowed())
						{
							return call->finish(
								core::mcp::tool_result::error("Following a web link needs -mcp-allow:network."));
						}
						navigate(resolved, false);
					}
					else if (!_page->click_link(text))
					{
						return call->finish(
							core::mcp::tool_result::error(std::format("No visible link contains '{}'.", text)));
					}

					host.answer_when(call, "click_link", [&host] { return host.settled(); }, 0.15,
					                 call->number("wait_s").value_or(20.0), false, [this, view_result](const bool met)
					{
						frame().redraw_now();
						return view_result(met);
					});
				};
				host.add(std::move(t), ui::agent_tier::read, true);
			}
		}

		void add_content_agent_tools(ui::agent_host& host)
		{
			add_page_text_tool(host);
			add_page_links_tool(host);
		}

		void add_page_text_tool(ui::agent_host& host)
		{
			core::mcp::tool t;
			t.name = "page_text";
			t.title = "Read visible page text and headings";
			t.description =
				"Extracts the visible text of the current page (skipping hidden elements, scripts and styles) "
				"and lists its headings (h1-h6). Supports offset and max_chars pagination.";
			t.input_schema =
				R"json({"type":"object","properties":{"offset":{"type":"integer","minimum":0,"description":"Character offset to start from (default 0)"},"max_chars":{"type":"integer","minimum":100,"maximum":100000,"description":"Maximum characters to return (default 12000)"}},"additionalProperties":false})json";
			t.annotations.read_only = true;
			t.annotations.idempotent = true;
			t.handler = [this](const core::mcp::call_ptr& call)
			{
				ensure_page_laid_out();
				auto* const d = _page ? _page->doc() : nullptr;
				if (!d || !d->root()) return call->finish(core::mcp::tool_result::error("No page is loaded."));

				const visible_text page(d->root());
				const auto& full = page.text;
				const auto& headings = page.headings;

				const size_t offset = static_cast<size_t>(call->number("offset").value_or(0));
				const size_t max_chars = static_cast<size_t>(call->number("max_chars").value_or(12000));
				const size_t start = std::min(offset, full.size());
				size_t end = std::min(full.size(), start + max_chars);
				// Avoid splitting a multi-byte UTF-8 character.
				while (end < full.size() && (static_cast<unsigned char>(full[end]) & 0xC0) == 0x80) ++end;
				const auto slice = full.substr(start, end - start);

				core::json::writer json;
				json.object()
					.text("url", _current_url)
					.text("title", _page_title)
					.integer("total_chars", static_cast<int64_t>(full.size()))
					.integer("offset", static_cast<int64_t>(start))
					.boolean("more", end < full.size())
					.key("headings")
					.array();
				for (const auto& h : headings)
				{
					json.object().integer("level", h.level).text("text", h.text);
					if (!h.id.empty()) json.text("id", h.id);
					json.end_object();
				}
				json.end_array().text("text", slice).end_object();
				call->finish(core::mcp::structured_result(std::format("{} ({})\n\n{}",
				                                                      _page_title.empty() ? _current_url : _page_title,
				                                                      _current_url, slice),
				                                          json.str()));
			};
			host.add(std::move(t), ui::agent_tier::read, true);
		}

		void add_page_links_tool(ui::agent_host& host)
		{
			core::mcp::tool t;
			t.name = "page_links";
			t.title = "List links on the page";
			t.description = "Lists visible links (<a href=...>) on the current page with their text and resolved URLs. "
							"Optionally narrows by contains and caps by limit.";
			t.input_schema =
				R"json({"type":"object","properties":{"contains":{"type":"string","description":"Optional case-insensitive filter on link text or href"},"limit":{"type":"integer","minimum":1,"maximum":1000,"description":"Maximum links to return (default 100)"}},"additionalProperties":false})json";
			t.annotations.read_only = true;
			t.annotations.idempotent = true;
			t.handler = [this](const core::mcp::call_ptr& call)
			{
				ensure_page_laid_out();
				auto* const d = _page ? _page->doc() : nullptr;
				if (!d || !d->root()) return call->finish(core::mcp::tool_result::error("No page is loaded."));

				const auto filter = call->text("contains");
				const size_t limit = static_cast<size_t>(call->number("limit").value_or(100));
				struct link_entry
				{
					std::string text;
					std::string href;
					std::string raw_href;
				};
				std::vector<link_entry> links;
				size_t total = 0;

				const std::function<void(const webvis::element*)> walk = [&](const webvis::element* el)
				{
					if (!el || el->skip()) return;
					if (!el->is_text_node() && el->get_display() == display_none) return;
					if (el->type() == el_anchor)
					{
						const auto raw = el->get_attr("href");
						if (!raw.empty())
						{
							std::string text = el->get_text();
							std::string clean;
							bool space = false;
							for (const char c : text)
							{
								if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
								{
									space = !clean.empty();
								}
								else
								{
									if (space) clean += ' ';
									space = false;
									clean += c;
								}
							}
							auto resolved = _current_url.empty() ? std::string(raw)
							                                     : platform::resolve_url(_current_url, raw);
							if (resolved.empty()) resolved = std::string(raw);
							const bool match = filter.empty() || core::ifind(clean, filter) != std::string_view::npos ||
							                   core::ifind(resolved, filter) != std::string_view::npos;
							if (match)
							{
								++total;
								if (links.size() < limit)
									links.push_back({std::move(clean), std::move(resolved), std::string(raw)});
							}
						}
					}
					const size_t n = el->get_children_count();
					for (size_t i = 0; i < n; ++i) walk(el->get_child(static_cast<int>(i)));
				};
				walk(d->root());

				core::json::writer json;
				json.object().integer("total", static_cast<int64_t>(total)).key("links").array();
				std::string summary = std::format("{} links (showing {}):", total, links.size());
				for (const auto& l : links)
				{
					json.object().text("text", l.text).text("href", l.href).text("raw_href", l.raw_href).end_object();
					summary += std::format("\n  [{}] -> {}", l.text.empty() ? "(no text)" : l.text, l.href);
				}
				json.end_array().end_object();
				call->finish(core::mcp::structured_result(std::move(summary), json.str()));
			};
			host.add(std::move(t), ui::agent_tier::read, true);
		}

		void add_interaction_agent_tools(ui::agent_host& host)
		{
			const auto ensure_laid_out = [this] { ensure_page_laid_out(); };

			{
				core::mcp::tool t;
				t.name = "page_scroll";
				t.title = "Scroll the page";
				t.description = "Scrolls the page by absolute CSS pixels (y), relative CSS pixels (delta), fraction of "
								"scrollable height (fraction 0..1), fragment anchor id (anchor), or to='top'/'bottom'.";
				t.input_schema =
					R"json({"type":"object","properties":{"y":{"type":"integer","minimum":0,"description":"Absolute scroll offset in CSS pixels"},"delta":{"type":"integer","description":"Relative scroll change in CSS pixels (positive scrolls down)"},"fraction":{"type":"number","minimum":0,"maximum":1,"description":"Scroll position as a fraction 0..1"},"anchor":{"type":"string","description":"Element id or <a name> to scroll to"},"to":{"type":"string","enum":["top","bottom"],"description":"Jump to top or bottom"}},"additionalProperties":false})json";
				t.annotations.read_only = true;
				t.handler = [this, ensure_laid_out](const core::mcp::call_ptr& call)
				{
					ensure_laid_out();
					if (!_page || !_page->has_document())
						return call->finish(core::mcp::tool_result::error("No page is loaded."));
					const int max_y = std::max(0, _page->content_height() - _page->viewport_height());
					if (const auto anchor = call->text("anchor"); !anchor.empty())
					{
						const auto name = anchor.starts_with('#') ? anchor.substr(1) : anchor;
						_page->scroll_to_anchor(name);
					}
					else if (const auto to = call->text("to"); !to.empty())
					{
						_page->scroll_by_reader(to == "bottom" ? max_y : 0);
					}
					else if (const auto frac = call->number("fraction"))
					{
						_page->scroll_by_reader(static_cast<int>(std::lround(*frac * max_y)));
					}
					else if (const auto y = call->number("y"))
					{
						_page->scroll_by_reader(static_cast<int>(*y));
					}
					else if (const auto delta = call->number("delta"))
					{
						_page->scroll_by_reader(_page->scroll_position() + static_cast<int>(*delta));
					}

					const int pos = _page->scroll_position();
					const double cur_frac = max_y > 0 ? static_cast<double>(pos) / max_y : 0.0;
					core::json::writer json;
					json.object()
						.integer("scroll_y", pos)
						.integer("viewport_height", _page->viewport_height())
						.integer("content_height", _page->content_height())
						.number("fraction", std::round(cur_frac * 1000.0) / 1000.0)
						.end_object();
					call->finish(core::mcp::structured_result(std::format("Scrolled to y={} of {} ({:.0f}%)", pos,
					                                                      max_y, cur_frac * 100.0),
					                                          json.str()));
				};
				host.add(std::move(t), ui::agent_tier::read, true);
			}

			{
				core::mcp::tool t;
				t.name = "page_find";
				t.title = "Find text in the page";
				t.description =
					"Finds text in the current page, highlights matches, scrolls the current match into view, and "
					"returns match counts. Pass step='next' or 'previous' to move between matches, or clear=true to "
					"close the find bar.";
				t.input_schema =
					R"json({"type":"object","properties":{"query":{"type":"string","description":"Text to find in the page"},"step":{"type":"string","enum":["next","previous"],"description":"Step to next or previous match"},"clear":{"type":"boolean","description":"Close the find bar and clear highlights"}},"additionalProperties":false})json";
				t.annotations.read_only = true;
				t.handler = [this, ensure_laid_out](const core::mcp::call_ptr& call)
				{
					ensure_laid_out();
					if (!_page || !_page->has_document())
						return call->finish(core::mcp::tool_result::error("No page is loaded."));
					if (call->flag("clear", false))
					{
						close_find();
					}
					else
					{
						if (call->has("query"))
						{
							const auto q = call->text("query");
							if (!_finding) open_find();
							if (auto* const box = find_box()) box->text(q);
							_page->find(q);
						}
						if (const auto step = call->text("step"); !step.empty())
						{
							find_step(step != "previous");
						}
					}

					const auto count = static_cast<int>(_page->matches().size());
					const auto current = count > 0 && _page->current_match() >= 0 ? _page->current_match() + 1 : 0;
					core::json::writer json;
					json.object()
						.boolean("finding", _finding)
						.text("query", _page->find_query())
						.integer("matches", count)
						.integer("current", current)
						.end_object();
					call->finish(core::mcp::structured_result(_finding
					                                              ? std::format("Find '{}': match {} of {}",
					                                                            _page->find_query(), current, count)
					                                              : std::string("Find cleared"),
					                                          json.str()));
				};
				host.add(std::move(t), ui::agent_tier::read, true);
			}

			{
				core::mcp::tool t;
				t.name = "page_inspect";
				t.title = "Inspect CSS layout stats and box tree";
				t.description =
					"Runs libwebvis layout analysis on the current page: reports dimensions, element/text/image "
					"counts, layout anomalies (overflow, negative boxes, unsized images) and the laid-out box tree "
					"up to max_depth.";
				t.input_schema =
					R"json({"type":"object","properties":{"max_depth":{"type":"integer","minimum":0,"maximum":16,"description":"Box tree depth to dump (0 omits box lines; default 4)"},"max_boxes":{"type":"integer","minimum":1,"maximum":2000,"description":"Maximum box lines to return (default 200)"}},"additionalProperties":false})json";
				t.annotations.read_only = true;
				t.annotations.idempotent = true;
				t.handler = [this, ensure_laid_out](const core::mcp::call_ptr& call)
				{
					ensure_laid_out();
					auto* const d = _page ? _page->doc() : nullptr;
					if (!d) return call->finish(core::mcp::tool_result::error("No page is loaded."));
					const int max_depth = static_cast<int>(call->number("max_depth").value_or(4));
					const size_t max_boxes = static_cast<size_t>(call->number("max_boxes").value_or(200));

					std::vector<std::string> anomalies;
					const auto stats = d->analyse_layout(&anomalies);
					const auto boxes = max_depth > 0 ? d->dump_boxes(max_depth) : std::vector<std::string>{};

					core::json::writer json;
					json.object()
						.text("url", _current_url)
						.integer("width", d->width())
						.integer("height", d->height())
						.key("stats")
						.object()
						.integer("elements", stats.elements)
						.integer("text_nodes", stats.text_nodes)
						.integer("images", stats.images)
						.integer("max_depth", stats.max_depth)
						.integer("right_edge", stats.right_edge)
						.integer("overflow_x", stats.overflow_x)
						.integer("negative_x", stats.negative_x)
						.integer("zero_area_text", stats.zero_area_text)
						.integer("unsized_image", stats.unsized_image)
						.integer("negative_size", stats.negative_size)
						.integer("hidden_subtrees", stats.hidden_subtrees)
						.end_object()
						.key("anomalies")
						.array();
					for (const auto& a : anomalies) json.text(a);
					json.end_array().key("boxes").array();
					for (size_t i = 0; i < boxes.size() && i < max_boxes; ++i) json.text(boxes[i]);
					json.end_array().end_object();

					auto text = std::format("Layout {}x{}: {} elements, {} text, {} images, {} anomalies", d->width(),
					                        d->height(), stats.elements, stats.text_nodes, stats.images,
					                        anomalies.size());
					for (size_t i = 0; i < anomalies.size() && i < 20; ++i) text += "\n  ! " + anomalies[i];
					call->finish(core::mcp::structured_result(std::move(text), json.str()));
				};
				host.add(std::move(t), ui::agent_tier::read, true);
			}
		}

		void add_agent_tools(ui::agent_host& host)
		{
			add_navigation_agent_tools(host);
			add_content_agent_tools(host);
			add_interaction_agent_tools(host);
		}

		// What the window shows, for ui_state and the tools that act: the page and its title, the history either side of
		// it, the zoom and full screen, and what the find bar looks for.
		std::string agent_view(core::json::writer& json, size_t /*listed*/) override
		{
			const auto* const edit = address();
			const auto address = edit ? edit->text() : std::string{};
			json.text("url", _current_url);
			json.text("title", _page_title);
			if (address != _current_url) json.text("address", address);
			json.boolean("back", can_go_back());
			json.boolean("forward", can_go_forward());
			json.integer("zoom", zoom_percent());
			json.boolean("full_screen", _full_screen);
			json.boolean("finding", _finding);
			if (_finding) json.text("find", find_text()).text("matches", find_count());
			if (_page)
				json.integer("scroll_y", _page->scroll_position()).integer("content_height", _page->content_height());

			auto text = std::format("{} at {}", _page_title.empty() ? "A page with no title" : _page_title,
			                        _current_url);
			if (zoom_percent() != 100) text += std::format(", zoomed to {}%", zoom_percent());
			if (_full_screen) text += ", full screen";
			if (_finding) text += std::format("; finding \"{}\", {}", find_text(), find_count());
			return text;
		}

		// The main menu's commands, each named by its id - find, zoom_in, history_back, and reset_zoom and full_screen
		// whatever the Zoom row shows - and the pages History and Bookmarks list by their text after those menus' ids:
		// bookmarks_wikipedia. Cut, Copy and Paste use the clipboard, a bookmark opens a web page, and Exit, which would
		// end the session, is the user's alone.
		std::vector<ui::agent_command> agent_commands() override
		{
			auto result = ui::agent_commands_of(main_menu());
			for (auto& c : result)
			{
				if (c.name == "cut" || c.name == "copy" || c.name == "paste")
				{
					c.need = ui::agent_tier::write;
					c.why = "uses the clipboard";
				}
				else if (c.name.starts_with("bookmarks_"))
				{
					c.need = ui::agent_tier::network;
					c.why = "opens a web page";
				}
				else if (c.name == "exit")
				{
					c.need = ui::agent_tier::refused;
					c.why = "ends the session";
					c.user_may_run = true;
				}
			}
			return result;
		}

		void stop() override
		{
			if (_pending)
			{
				_pending->cancel();
				_pending.reset();
			}
			if (_http) _http->stop();
		}

		void final_exit() override
		{
			g_host.stop_network();
			shell::final_exit();
		}

		void handle_tick()
		{
			_tooltips.tick();
			if (_eval_url.empty()) return;
			const auto now = std::chrono::steady_clock::now();
			const auto elapsed = now - _eval_started;
			const auto quiet = now - _eval_last_activity;
			const bool settled = _eval_page_loaded && _eval_pending_resources == 0;
			// Each step waits for the page before it to settle, and the cap grows with the steps.
			const auto cap = std::chrono::seconds(60 + 30 * static_cast<int>(_options.eval_steps.size()));
			if (settled && _eval_step < _options.eval_steps.size() && quiet >= std::chrono::seconds(2) && elapsed < cap)
			{
				run_eval_step(_options.eval_steps[_eval_step++]);
				return;
			}
			if ((settled && quiet >= std::chrono::seconds(5)) || elapsed >= cap)
			{
				eval_log(std::format("Evaluation complete: pending={}, failed={}, timed_out={}",
				                     _eval_pending_resources, _eval_failed_resources, elapsed >= cap));
				log_eval_state();
				capture_window();
				window().close();
			}
		}

		// What a reader would see of the navigation: where the page is, what the address bar and the title say.
		void log_eval_state()
		{
			const auto* const edit = address();
			eval_log(std::format("State: url={} address={} title={} scroll={} back={} forward={}", _current_url,
			                     edit ? edit->text() : std::string(), _page_title, _page ? _page->scroll_position() : 0,
			                     can_go_back(), can_go_forward()));
		}

		// One step of an --eval: run: "click:<link text>", "back", "forward", "scroll:<y>" or "open:<url>".
		void run_eval_step(const std::string& step)
		{
			log_eval_state();
			eval_log(std::format("Step: {}", step));
			_eval_last_activity = std::chrono::steady_clock::now();
			const auto colon = step.find(':');
			const auto action = step.substr(0, colon);
			const auto argument = colon == std::string::npos ? std::string() : step.substr(colon + 1);
			if (action == "click")
			{
				if (!_page || !_page->click_link(argument)) eval_log(std::format("No link reads: {}", argument));
			}
			else if (action == "back") go_back();
			else if (action == "forward") go_forward();
			else if (action == "scroll" && _page) _page->scroll_by_reader(safe_stoi(argument, 0));
			else if (action == "open") navigate_typed(argument);
			else eval_log(std::format("Unknown step: {}", step));
		}

		// ── frame_host ──
		void on_window_layout(render::measure_context& mc, const core::sizei extent, const bool is_minimized) override
		{
			if (ui::update_caption_commands(_caption_commands, window()) && _caption_bar)
				_caption_bar->update_button_state(true, false);
			g_host.set_measure_context(&mc);
			shell::on_window_layout(mc, extent, is_minimized);
			g_host.set_measure_context(nullptr);
			// The suggestions follow the address bar
			if (_address_box) _address_box->layout_changed();
		}

		// A press on the title bar's own ground drags the window, whose caption the browser draws.
		bool is_caption_area(const core::pointi loc) const override
		{
			return _title_bar && _title_bar->is_caption_area(loc);
		}

		bool on_event(const ui::frame_event& event) override
		{
			return ui::dispatch_or(
				event, [this](const ui::frame_event& e) { return shell::on_event(e); },
				[this](const ui::tick_event&) { handle_tick(); },
				[this](const ui::command_hover_event& e) { _tooltips.hover(frame(), e.command, e.window_bounds); },
				[this](const ui::activate_event& e)
			{
				shell::on_event(e);
				if (e.is_active) return;
				_tooltips.hide();
				// The suggestions are a window of their own, which is not left over another application
				if (_address_box && _address_box->active()) _address_box->focus_changed(false);
			},
				[this](const ui::focus_changed_event& e)
			{
				shell::on_event(e);
				// The suggestions come once something is typed, or Down asks for them; leaving the bar ends them
				if (e.has_focus || !_address_box || e.child != address()) return;
				_address_box->focus_changed(false);
				restore_address();
			},
				// The page takes the pointer itself, and of its buttons the left alone. Nothing in the tree offers a
				// controller, and the element host's hit testing would repaint the window on every move for want of one,
				// so it is passed over.
				[this](const ui::pointer_move_event& e)
			{
				if (_page) _page->pointer_move(e.loc);
			},
				[this](const ui::pointer_down_event& e)
			{
				if (e.button != platform::pointer_button::left) return;
				frame().focus();
				if (_page) _page->pointer_down(e.loc, e.keys);
			},
				[this](const ui::pointer_up_event& e)
			{
				if (e.button != platform::pointer_button::left) return;
				if (_page) _page->pointer_up(e.loc, e.keys);
			}, [this](const ui::pointer_leave_event&)
			{
				if (_page) _page->pointer_leave();
			}, [](const ui::drag_leave_event&) {});
		}
		platform::drop_effect drag_over(const platform::clipboard_data& data, const platform::key_state,
		                                const core::pointi) override
		{
			return data.has_drop_files() ? platform::drop_effect::copy : platform::drop_effect::none;
		}
		platform::drop_effect drag_drop(platform::clipboard_data& data, const platform::key_state,
		                                const core::pointi) override
		{
			open_dropped_files(data);
			return data.has_drop_files() ? platform::drop_effect::copy : platform::drop_effect::none;
		}

	private:
		// What the HTTP session's workers hand back to the UI thread reaches the browser only while it is there: last,
		// so it goes first.
		platform::ui_scope _scope;
	};

	void register_chrome_icons()
	{
		const auto font = platform::embedded_resource_data("FluentSystemIcons-Resizable.ttf");
		if (!font.empty()) render::set_icon_font({font.data(), font.size()});
		ui::set_chrome_icons({
			.check = icon_index::check,
			.checkbox_off = icon_index::checkbox_off,
			.checkbox_on = icon_index::checkbox_on,
			.radio_off = icon_index::radio_off,
			.radio_on = icon_index::radio_on,
			.close = icon_index::close,
			.maximize = icon_index::maximize,
			.minimize = icon_index::minimize,
			.restore = icon_index::restore,
			.more = icon_index::more,
		});
	}

	// The browser's own cases, run in the same table as the engine's
	// (webvis::run_tests) by the self-test.
	void register_shell_tests(webvis::tests& t)
	{
		t.register_test("Shell: typed text with a scheme, a drive or a port", []
		{
			should::equal(true, has_scheme("https://example.com/"), "https");
			should::equal(true, has_scheme("about:blank"), "about");
			should::equal(true, has_scheme("res://test.htm"), "res");
			should::equal(false, has_scheme("c:\\pages\\a.html"), "drive letter");
			should::equal(false, has_scheme("localhost:8080/a"), "port");
			should::equal(false, has_scheme("example.com"), "bare host");
		});

		t.register_test("Shell: same document whatever the fragment", []
		{
			should::equal(true, same_document("https://a.test/p#x", "https://a.test/p#y"), "fragments");
			should::equal(false, same_document("https://a.test/p", "https://a.test/q"), "other page");
			should::equal(false, same_document("https://a.test/P", "https://a.test/p"), "web paths keep case");
			should::equal(true, same_document("C:\\Dir\\Page.html#a", "C:/Dir/Page.html"), "either separator");
			should::equal(core::case_insensitive_path_identity, same_document("/Dir/Page.html", "/dir/page.html"),
			              "case tells local files apart where the file system does");
		});

		t.register_test("Shell: a switch starts with a dash, or on Windows a slash", []
		{
			should::equal(true, is_switch("--test-offline"), "a dash");
			should::equal(true, is_switch("-v"), "a single dash");
			should::equal(core::windows_path_semantics, is_switch("/home/pages/a.html"), "a rooted path off Windows");
			should::equal(false, is_switch("example.com"), "a host");
		});

		t.register_test("Shell: the address suggests the pages visited, then the bookmarks, as typed", []
		{
			std::vector<std::string> visited = {"https://example.com/b", "https://example.com/a"};
			const auto all = suggest_urls(visited, "");
			should::equal(8, static_cast<int>(all.size()), "eight at most");
			should::equal("https://example.com/b", all[0], "the latest page first");
			should::equal("https://www.google.com/", all[2], "then the bookmarks");
			const auto typed = suggest_urls(visited, "WIKI");
			should::equal(1, static_cast<int>(typed.size()), "those that hold what was typed, whatever its case");
			should::equal("https://en.wikipedia.org/wiki/Main_Page", typed[0], "a bookmark");

			url_provider provider;
			provider.visited = [&visited]
			{
				return visited;
			};
			std::string opened;
			provider.open = [&opened](const std::string& text)
			{
				opened = text;
			};
			ui::completion_query q;
			q.text = "example.com/a";
			const auto results = provider.prepare(q)();
			should::equal(1, static_cast<int>(results.items.size()), "the bar's suggestions are those");
			should::EqualTrue(results.items[0].text_spans.size() == 1 && results.items[0].text_spans[0].offset == 8 &&
			                      results.items[0].text_spans[0].length == 13,
			                  "with what was typed marked in them");
			provider.commit(q, nullptr);
			should::equal("example.com/a", opened, "Enter with none chosen opens what was typed");
			provider.commit(q, &results.items[0]);
			should::equal("https://example.com/a", opened, "and with one chosen, that one");
		});

		// Each entry of a menu by its name, | for a separator and [ ] round a row of buttons.
		const auto describe_menu = [](const std::vector<ui::command_ptr>& items)
		{
			std::vector<std::string> parts;
			for (const auto& c : items)
			{
				if (!c) parts.emplace_back("|");
				else if (c->buttons.empty()) parts.push_back(ui::parse_mnemonic(c->text).text);
				else
				{
					std::string row;
					for (const auto& b : c->buttons)
						row += (row.empty() ? "" : ", ") + ui::parse_mnemonic(b->text).text;
					parts.push_back("[" + row + "]");
				}
			}
			std::string text;
			for (const auto& part : parts) text += (text.empty() ? "" : ", ") + part;
			return text;
		};

		// Chrome's menu, as far as Potato goes, behind "..." and Alt+F.
		t.register_test("Shell: the main menu is Chrome's, as far as Potato goes", [describe_menu]
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {1280, 800});

			const auto menu = app->main_menu();
			should::equal("Open file..., |, History, Bookmarks, |, [Cut, Copy, Paste], |, "
			              "[Zoom out, 100%, Zoom in, Full screen], |, Find..., |, About Potato, Exit",
			              describe_menu(menu), "what Potato does, in the order Chrome has it");
			for (const auto& c : menu)
				if (c && c->buttons.empty())
					should::EqualTrue(c->icon != icon_index::none, std::format("{} has an icon", c->text).c_str());
			should::equal("ctrl+O", ui::accelerator_text(*menu[0]), "with its keys");
			should::equal("ctrl+F", ui::accelerator_text(*menu[9]), "Find's too");
			const auto history = menu[2]->menu();
			should::equal("Back, Forward", describe_menu(history), "History has nowhere to go yet");
			should::equal("No page before this one", history[0]->disabled_reason, "and says why, which the menu shows");
			should::equal("alt+left", ui::accelerator_text(*history[0]), "with Chrome's key for Back");
			should::equal("Google, Wikipedia, BBC News, Hacker News, GitHub, Stack Overflow, Reddit, Diffractor",
			              describe_menu(menu[3]->menu()), "the bookmarks the address bar suggests");
			const auto& off = menu[5]->buttons;
			should::EqualTrue(!off[0]->enable && !off[1]->enable && !off[2]->enable &&
			                      off[2]->disabled_reason == "No text box has the keyboard",
			                  "the Edit row works a text box, and only while one has the keyboard");
			should::equal("ctrl+X", ui::accelerator_text(*off[0]), "its buttons' keys in their tooltips");

			menu[menu.size() - 2]->invoke();
			should::equal("Back, Forward, |, res://test.htm", describe_menu(app->main_menu()[2]->menu()),
			              "About Potato is the page History then lists");
			window.layout();
			should::equal("Back, Forward, |, Potato", describe_menu(app->main_menu()[2]->menu()),
			              "by its title once it has named itself");

			const auto shown = app->menu_bar()->buttons();
			should::EqualTrue(shown.size() == 1 && shown.front().command == app->menu_command(),
			                  "\"...\" has its place in the title bar");
			const auto& placed = app->title_bar()->arrangement();
			should::EqualTrue(!placed.menu.is_empty() && placed.menu.left > placed.address.right &&
			                      placed.menu.right < placed.caption.left,
			                  "beside the address, clear of the window's buttons");
			should::EqualTrue(app->menu_command()->icon == icon_index::more, "drawn as \"...\"");
			should::equal(platform::alt_activates_menu_bar ? "Settings and more (Alt+F)" : "Settings and more",
			              app->menu_command()->tooltip_text, "and named as Edge names it");

			window.click(app->menu_bar()->button_bounds(app->menu_command()).center());
			should::equal(1, static_cast<int>(window.menus.size()), "a press on it drops the menu down");
			should::equal(describe_menu(app->main_menu()), describe_menu(window.menus.back()), "the main menu");
			if constexpr (platform::alt_activates_menu_bar)
			{
				should::EqualTrue(app->key_down(platform::key::f, {.alt = true}), "Alt+F is taken");
				should::equal(2, static_cast<int>(window.menus.size()), "and drops the menu down from the button");
			}

			window.click(app->address()->window_bounds().center());
			app->address()->select_all();
			const auto on = app->main_menu()[5]->buttons;
			should::EqualTrue(app->address()->has_focus() && on[0]->enable && on[1]->enable && on[2]->enable,
			                  "typing an address, the Edit row cuts, copies and pastes it");
			if constexpr (platform::alt_activates_menu_bar)
			{
				should::EqualTrue(app->key_down(platform::key::f, {.alt = true}) && window.menus.size() == 3,
				                  "and Alt+F still opens the menu");
			}
		});

		// Page zoom, as Chrome's: Ctrl+Plus, Ctrl+Minus and Ctrl+0, or the Zoom row's buttons, through Chrome's levels;
		// the page is laid out the zoom times narrower and drawn the zoom times larger.
		t.register_test("Shell: page zoom", [describe_menu]
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {1280, 800});
			app->page()->load_html("about:zoom", "<p>Zoom</p>");
			window.layout();
			const auto usual = app->page()->layout_width();
			const auto zoom_row = [&app]
			{
				return app->main_menu()[7]->buttons;
			};

			const platform::key_state ctrl{.control = true};
			should::EqualTrue(app->key_down(platform::key::equal, ctrl), "Ctrl+Plus is taken");
			should::equal(110, static_cast<int>(std::lround(app->page()->zoom() * 100)), "and zooms in a level");
			should::equal("110%", zoom_row()[1]->text, "which the Zoom row shows");
			should::EqualTrue(app->key_down(platform::key::equal, {.control = true, .shift = true}),
			                  "Ctrl+Shift+= is Ctrl+Plus where + is shifted");
			should::equal(125, static_cast<int>(std::lround(app->page()->zoom() * 100)), "a level more");
			app->key_down(platform::key::minus, ctrl);
			app->key_down(platform::key::numpad_subtract, ctrl);
			should::equal(100, static_cast<int>(std::lround(app->page()->zoom() * 100)), "Ctrl+Minus zooms out");

			for (auto i = 0; i < 5; ++i) zoom_row()[2]->invoke();
			should::equal("200%", zoom_row()[1]->text, "Zoom in goes on through Chrome's levels");
			window.layout();
			should::EqualTrue(std::abs(app->page()->layout_width() * 2 - usual) <= 16,
			                  "and the page is laid out half as wide at 200%");
			should::EqualTrue(app->key_down(platform::key::d0, ctrl), "Ctrl+0");
			should::equal(100, static_cast<int>(std::lround(app->page()->zoom() * 100)), "puts it back");
			zoom_row()[2]->invoke();
			zoom_row()[1]->invoke();
			should::equal("100%", zoom_row()[1]->text, "as the zoom shown in the row does");

			for (auto i = 0; i < 20; ++i) app->key_down(platform::key::equal, ctrl);
			const auto row = zoom_row();
			should::equal("500%", row[1]->text, "Chrome's largest");
			should::EqualTrue(!row[2]->enable && row[2]->disabled_reason == "The page is as large as it goes",
			                  "beyond which Zoom in is dimmed and says why");
			should::equal("Zoom out, 500%, Zoom in, Full screen", describe_menu(row), "the row's buttons");
		});

		// Find in page, as Chrome's: Ctrl+F opens a bar under the title bar, what is typed there is lit wherever it is
		// on the page and the bar counts it; Enter and F3 go to the next, Shift with them the one before, and Escape
		// closes the bar.
		t.register_test("Shell: find in page", []
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {1280, 800});
			app->page()->load_html("about:find", "<h1>Potato</h1><p>A potato is a starchy tuber.</p>"
			                                     "<p>Potatoes are eaten across the world.</p>");
			window.layout();

			should::EqualTrue(app->key_down(platform::key::f, {.control = true}), "Ctrl+F is taken");
			window.layout();
			should::EqualTrue(app->finding() && app->find_box()->has_focus(), "and opens the find bar, typed into");
			window.type("potato");
			should::equal(3, static_cast<int>(app->page()->matches().size()), "every match, in any case, is found");
			should::equal("1/3", app->find_count(), "counted, the first current");
			const auto& lit = app->page()->matches();
			should::EqualTrue(lit[0].front().y < lit[1].front().y && lit[1].front().y < lit[2].front().y,
			                  "in the order they are read");

			should::EqualTrue(app->key_down(platform::key::f3, {}), "F3");
			should::equal("2/3", app->find_count(), "goes to the next");
			should::EqualTrue(app->key_down(platform::key::enter, {}), "so does Enter in the bar");
			should::equal("3/3", app->find_count(), "to the last");
			app->key_down(platform::key::enter, {});
			should::equal("1/3", app->find_count(), "and round to the first");
			should::EqualTrue(app->key_down(platform::key::f3, {.shift = true}), "Shift+F3");
			should::equal("3/3", app->find_count(), "goes back");

			window.type(" is");
			should::equal(1, static_cast<int>(app->page()->matches().size()), "a match may span words");
			should::EqualTrue(app->page()->matches().front().size() >= 2, "each word of it lit");
			window.type("x");
			should::equal("0/0", app->find_count(), "and what is not there counts none");

			should::EqualTrue(app->key_down(platform::key::escape, {}), "Escape");
			window.layout();
			should::EqualTrue(!app->finding() && app->page()->matches().empty(), "closes the bar and the lights");

			// A label a page keeps for screen readers, one pixel square and hiding what overflows it, shows nothing
			app->page()->load_html("about:hidden", "<p>A potato.</p><div style=\"position:absolute;width:1px;"
			                                       "height:1px;overflow:hidden\">potato, for a screen reader</div>");
			window.layout();
			app->key_down(platform::key::f, {.control = true});
			window.layout();
			window.type("potato");
			should::equal("1/1", app->find_count(), "so it is not found");
		});

		// F11, or the Zoom row's button, fills the screen with the page, as Chrome's full screen does: the title bar
		// gives the page its room, and F11 puts it back.
		t.register_test("Shell: full screen", []
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {1280, 800});
			should::EqualTrue(app->key_down(platform::key::f11, {}), "F11 is taken");
			should::EqualTrue(app->full_screen() && !app->title_bar()->is_visible(), "and the page fills the screen");
			should::equal("Exit full screen", app->main_menu()[7]->buttons[3]->text,
			              "which the Zoom row offers to end");
			app->main_menu()[7]->buttons[3]->invoke();
			should::EqualTrue(!app->full_screen() && app->title_bar()->is_visible(), "as it does");
		});

		// The title bar names the page on screen, which names itself as it is laid out: the bar is laid out again once
		// the window is idle, to fit the name.
		t.register_test("Shell: the title bar names the page", []
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {1280, 800});
			app->page()->load_html("about:titled", "<title>A page with a longer title</title><p>Text</p>");
			window.layout();
			should::equal("A page with a longer title", app->title_bar()->name(), "the page names the bar");
			const auto before = app->title_bar()->name_bounds().width();
			app->idle();
			should::EqualTrue(app->title_bar()->name_bounds().width() > before,
			                  "which is laid out again to fit the name, once the window is idle");
		});

		// Chrome's keys: Alt+Left and Alt+Right through the history, F5 and Ctrl+R to reload, and Home to the start
		// page, under its own address; Back and Forward, dimmed, say why, in a narrow window's compact bar too.
		t.register_test("Shell: Chrome's keys for the history, reloading and home", []
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {560, 400});
			const auto menu = app->main_menu();
			menu[menu.size() - 2]->invoke();
			auto* const compact = app->title_bar()->arrangement().leading.get();
			const auto back_button = [&compact]
			{
				const auto shown = compact ? compact->buttons() : std::vector<ui::toolbar::shown_button>{};
				return shown.empty() ? ui::toolbar::shown_button{} : shown.front();
			};
			should::EqualTrue(back_button().command && !back_button().enabled,
			                  "a narrow window's Back is dimmed with nowhere to go back to");
			should::equal("No page before this one", back_button().command->disabled_reason, "and says why");

			const auto missing = std::string(core::windows_path_semantics ? "C:\\nowhere\\page.html"
			                                                              : "/nowhere/page.html");
			app->address()->text(missing);
			app->address_box()->typed(missing);
			app->address_box()->key(platform::key::enter, {});
			should::equal(missing, app->address()->text(), "a page that is not there");
			should::EqualTrue(back_button().enabled, "after which Back is not dimmed");

			should::EqualTrue(app->key_down(platform::key::left, {.alt = true}), "Alt+Left is taken");
			should::equal("res://test.htm", app->address()->text(), "and goes back");
			should::EqualTrue(app->key_down(platform::key::right, {.alt = true}), "Alt+Right");
			should::equal(missing, app->address()->text(), "goes forward");
			should::EqualTrue(app->key_down(platform::key::f5, {}) &&
			                      app->key_down(platform::key::r, {.control = true}),
			                  "F5 and Ctrl+R are taken");
			should::equal(missing, app->address()->text(), "reloading the page");
			should::EqualTrue(app->key_down(platform::key::browser_home, {}), "the keyboard's Home");
			should::equal("res://test.htm", app->address()->text(), "opens the start page, as About Potato does");
		});

		// An agent's ui_state says what the window shows: the page, its title, the zoom and the find bar.
		t.register_test("Shell: an agent is told what the window shows", []
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {1280, 800});
			const auto menu = app->main_menu();
			menu[menu.size() - 2]->invoke();
			window.layout();
			const auto view = [&app]
			{
				core::json::writer json;
				json.object();
				const auto text = app->agent_view(json, 20);
				json.end_object();
				return std::pair{json.str(), text};
			};
			const auto [shown, said] = view();
			should::EqualTrue(shown.find(R"("url":"res://test.htm","title":"Potato")") != std::string::npos &&
			                      shown.find(R"("zoom":100)") != std::string::npos,
			                  "the page, its title and its zoom");
			should::equal("Potato at res://test.htm", said, "and as a sentence");
			app->key_down(platform::key::f, {.control = true});
			window.type("potato");
			should::EqualTrue(view().first.find(R"("finding":true,"find":"potato")") != std::string::npos,
			                  "and what the find bar looks for");
		});

		// An agent's session runs the main menu's commands by name: the same names at any zoom and in full screen,
		// each with what it needs of the session.
		t.register_test("Shell: an agent's commands are the main menu's", []
		{
			const auto app = std::make_unique<potato_app>();
			ui::test::fake_window window(app->make_content(), {1280, 800});
			const auto names = [&app]
			{
				std::string text;
				for (const auto& c : app->agent_commands())
					if (!c.name.starts_with("history_") && !c.name.starts_with("bookmarks_"))
						text += (text.empty() ? "" : ", ") + c.name;
				return text;
			};
			const auto named = [&app](const std::string_view name)
			{
				const auto commands = app->agent_commands();
				const auto found = std::ranges::find_if(commands,
				                                        [name](const ui::agent_command& c) { return c.name == name; });
				return found == commands.end() ? ui::agent_command{} : *found;
			};

			const auto usual = names();
			should::equal("open_file, history, bookmarks, cut, copy, paste, zoom_out, reset_zoom, zoom_in, "
			              "full_screen, find, about_potato, exit",
			              usual, "each row and button, by its words");
			should::EqualTrue(named("history_back").command != nullptr && named("bookmarks_wikipedia").command,
			                  "a submenu's rows after its own name");
			app->key_down(platform::key::equal, {.control = true});
			app->key_down(platform::key::f11, {});
			should::equal(usual, names(), "the same at 110% and in full screen");
			named("reset_zoom").command->invoke();
			should::equal(100, static_cast<int>(std::lround(app->page()->zoom() * 100)), "reset_zoom puts it back");
			named("full_screen").command->invoke();
			should::EqualTrue(!app->full_screen(), "and full_screen leaves full screen");

			should::EqualTrue(named("copy").need == ui::agent_tier::write, "the clipboard needs leave to write");
			should::EqualTrue(named("bookmarks_wikipedia").need == ui::agent_tier::network,
			                  "a bookmark needs the network");
			const auto exit = named("exit");
			should::EqualTrue(exit.need == ui::agent_tier::refused && exit.user_may_run,
			                  "and Exit is the user's alone");
			should::EqualTrue(named("find").need == ui::agent_tier::read, "what stays in the window needs nothing");
		});

		t.register_test("Shell: the title bar's artwork is embedded on every platform", []
		{
			const auto artwork = platform::load_app_icon();
			should::EqualTrue(artwork && artwork->dimensions() == core::sizei{128, 128},
			                  "Potato's icon, 128 pixels square");
		});

		t.register_test("Shell: fragments are percent-decoded", []
		{
			should::equal("caf\xC3\xA9", percent_decode("caf%C3%A9"), "UTF-8");
			should::equal("%zz and %4", percent_decode("%zz and %4"), "not an escape");
		});

		// --render writes its captures with the platform's encoder as opaque pictures, which its decoder reads back
		// exactly: the white a page is drawn over, which has no alpha, comes back white.
		t.register_test("Shell: a PNG capture decodes to the pixels encoded", []
		{
			auto picture = std::make_shared<core::surface>();
			constexpr int width = 301;
			constexpr int height = 67;
			picture->alloc(width, height, core::pixel_format::bgra8);
			for (int y = 0; y < height; ++y)
			{
				auto* pixel = picture->pixels_line(y);
				for (int x = 0; x < width; ++x, pixel += 4)
				{
					// Runs of the page's white, broken by a pattern of ink.
					const bool ink = x % 37 < 5 || (x * y) % 11 == 0;
					pixel[0] = ink ? static_cast<uint8_t>(x * 7 + y) : 255;
					pixel[1] = ink ? static_cast<uint8_t>(y * 3) : 255;
					pixel[2] = ink ? static_cast<uint8_t>(x ^ y) : 255;
					pixel[3] = ink ? 255 : 0;
				}
			}

			const auto png = encode_capture(*picture);
			should::EqualTrue(png.size() > 8 && png.size() < static_cast<size_t>(width) * height * 3, "compressed");
			const auto decoded = platform::load_image_memory(png);
			should::EqualTrue(decoded && decoded->width() == width && decoded->height() == height, "decoded");
			for (int y = 0; y < height; ++y)
			{
				const auto* expected = picture->pixels_line(y);
				const auto* actual = decoded->pixels_line(y);
				for (int x = 0; x < width * 4; x += 4)
					should::EqualTrue(std::memcmp(expected + x, actual + x, 3) == 0 && actual[x + 3] == 255,
					                  std::format("pixel {},{}", x / 4, y).c_str());
			}
			should::equal("tmp/wiki-preview.png", preview_path("tmp/wiki.png"), "preview beside the capture");
			should::equal("tmp.d\\wiki-preview.png", preview_path("tmp.d\\wiki"), "a dot in a folder is no extension");
		});

		t.register_test("Shell: CSS font families as the platform's text engine takes them", []
		{
			should::equal("Linux Libertine,Georgia,Times,Times New Roman,Source Serif Pro,serif",
			              platform_font_families("Linux Libertine,Georgia,Times,Source Serif Pro,serif"),
			              "a heading's serif stack, with the name a browser also takes for Times");
			should::equal("Courier,Courier New,monospace", platform_font_families(" Courier , monospace "),
			              "spaces trimmed");
			should::equal("monospace", platform_font_families("ui-monospace"), "a generic name only CSS has");
			should::equal("No Such Font,serif", platform_font_families("No Such Font"),
			              "serif, a page's default, last");
			should::equal("serif", platform_font_families(""), "and alone");
		});

		// A page's font list used to be cut to its first family, which this machine seldom has: Wikipedia's
		// headings asked for Linux Libertine and got the system's substitute instead of Georgia.
		t.register_test("Shell: a font list draws with the first family installed", []
		{
			const auto heading = render::resolve_font_family(
				platform_font_families("Linux Libertine,Georgia,Times,serif"));
			should::EqualTrue(render::font_family_installed(heading), "a family the system has");
			if (render::font_family_installed("Georgia"))
				should::equal(render::resolve_font_family("Georgia"), heading, "Georgia, where there is one");
			should::equal(render::resolve_font_family("sans-serif"),
			              render::resolve_font_family(platform_font_families("No Such Web Font,sans-serif")),
			              "a web font the system lacks is passed over");
			should::equal(render::resolve_font_family("serif"),
			              render::resolve_font_family(platform_font_families("No Such Web Font")), "the default serif");
			// Windows lists no Courier, which is a bitmap face there.
			if (!render::font_family_installed("Courier") && render::font_family_installed("Courier New"))
				should::equal("Courier New", render::resolve_font_family(platform_font_families("Courier,monospace")),
				              "Courier New for Courier");
		});

		// A relative link on a page that was redirected resolves against where the page came from.
		t.register_test("Shell: a redirected page is addressed where it came from", []
		{
			should::equal("https://a.test/new", redirected_url("https://a.test/old", "https://a.test/new"),
			              "where the redirect led");
			should::equal("https://a.test/new#part", redirected_url("https://a.test/old#part", "https://a.test/new"),
			              "keeping the fragment asked for");
			should::equal("https://a.test/new#there",
			              redirected_url("https://a.test/old#part", "https://a.test/new#there"),
			              "unless the redirect names its own");
			should::equal("https://a.test/p#part", redirected_url("https://a.test/p#part", "https://a.test/p"),
			              "not redirected");
			should::equal("https://a.test/p", redirected_url("https://a.test/p", ""), "nowhere said");
		});

		// A data: URL carries its resource: it loads with no network, at the size of what it holds. (Read directly:
		// pumping the UI queue here would run what earlier tests left on it.)
		t.register_test("Shell: a data: image loads offline at its own size", []
		{
			const auto load = [](const std::string& url)
			{
				return read_data_url(webvis::resource_kind::image, url);
			};

			auto picture = std::make_shared<core::surface>();
			picture->alloc(3, 2, core::pixel_format::bgra8);
			for (int y = 0; y < 2; ++y) std::fill_n(picture->pixels_line(y), 3 * 4, uint8_t{0x80});
			const auto png = platform::encode_png(picture->view());
			auto image = load("data:image/png;base64," + base64_encode(png.data(), png.size()));
			should::EqualTrue(image.ok && image.image && image.image->dimensions().width == 3 &&
			                      image.image->dimensions().height == 2,
			                  "a PNG, 3 by 2");

			image = load("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='40' height='20'/%3E");
			should::EqualTrue(image.ok && image.image && image.image->dimensions().width == 40 &&
			                      image.image->dimensions().height == 20,
			                  "an SVG, as the frame of its size");

			should::EqualTrue(!load("data:image/png;base64,a").ok, "one that cannot be read fails");
		});

		t.register_test("Shell: command-line paths preserve backslashes", []
		{
			const auto tokens = command_line_tokens(
				R"("--layout:C:\code\apps\potato\src\potato\res\test.htm" "C:\My Pages\a.html")");
			should::EqualTrue(tokens.size() == 2, "two quoted arguments");
			should::equal(std::string(R"(--layout:C:\code\apps\potato\src\potato\res\test.htm)"), tokens[0],
			              "switch path");
			should::equal(std::string(R"(C:\My Pages\a.html)"), tokens[1], "file path");
			const auto agent = command_line_tokens("-mcp -mcp-allow:network,capture https://example.com/a,b");
			should::EqualTrue(agent.size() == 3 && agent[1] == "-mcp-allow:network,capture" &&
			                      agent[2] == "https://example.com/a,b",
			                  "a comma is part of its argument");
		});
		t.register_test("Shell: text measurement counts spaces", []
		{
			webvis::font_desc desc;
			desc.face = "Arial";
			desc.size = 16;
			const auto font = g_host.create_font(desc, nullptr);
			should::EqualTrue(g_host.text_width(font, " ") > 0, "a space has width");
			// The text engine once dropped the whitespace that ends a run, a no-break space as well as a space:
			// Wikipedia's `S.<span>&nbsp;</span>tuberosum` ran together.
			should::EqualTrue(g_host.text_width(font, "\xC2\xA0") > 0, "a no-break space has width");
			g_host.destroy_font(font);
		});
		// text/plain used to be parsed as HTML: <b> turned bold and lines ran together.
		t.register_test("Shell: plain text is shown, not parsed", []
		{
			should::equal(true, is_plain_text("text/plain; charset=utf-8"), "with a charset");
			should::equal(true, is_plain_text(" Text/Plain "), "case and spaces");
			should::equal(false, is_plain_text("text/html"), "html");
			should::equal(false, is_plain_text(""), "no type");
			const auto page = plain_text_page("a <b>c</b>\n\xE9", "text/plain; charset=iso-8859-1");
			should::EqualTrue(page.contains("a &lt;b&gt;c&lt;/b&gt;\n\xC3\xA9"), "escaped, decoded, line break kept");
		});

		// Downloads land in %TEMP%; every way a download can end must delete
		// its file. A download cancelled at exit used to leave it behind.
		t.register_test("Shell: a scratch file lives until its last owner lets go", []
		{
			auto scratch = scratch_file::create("pts");
			should::EqualTrue(scratch != nullptr, "created");
			const std::string body = "body";
			scratch->write(reinterpret_cast<const uint8_t*>(body.data()), body.size());
			scratch->close();
			const auto path = scratch->path();
			// the completion's copy
			auto reader = scratch;
			scratch.reset();
			should::EqualTrue(platform::exists(path), "kept while the completion holds it");
			reader.reset();
			should::EqualTrue(!platform::exists(path), "deleted by the last owner");
		});

		t.register_test("Shell: an abandoned scratch file goes at once, and only once", []
		{
			auto scratch = scratch_file::create("pts");
			should::EqualTrue(scratch != nullptr, "created");
			const auto path = scratch->path();
			scratch->discard();
			should::EqualTrue(!platform::exists(path), "discard deletes");
			const std::string late = "late";
			scratch->write(reinterpret_cast<const uint8_t*>(late.data()), late.size());
			should::EqualTrue(!platform::exists(path), "a late write is dropped");
			// The system may hand the freed name to the next download.
			should::EqualTrue(platform::open_file(path, platform::file_open_mode::create) != nullptr, "name reused");
			scratch.reset();
			const bool survived = platform::exists(path);
			platform::delete_file(path);
			should::EqualTrue(survived, "the old owner leaves the reused name alone");
		});
	}

	// Headless layout of a local HTML file. No window and no message loop, so
	// no async resource can ever land and the result is repeatable. Prints
	// "<file>: <w>x<h>" plus stage timings, structure and layout anomalies.
	int run_layout(const std::string& path, const int width, const int height, const int repeats, const bool verbose,
	               const int dump_depth, const bool dump_json)
	{
		const auto html = get_file_contents(path);
		if (html.empty())
		{
			platform::write_stdout(std::format("Layout: cannot read {}\n", path));
			return 11;
		}

		layout_result r;
		for (auto i = 0; i < std::max(1, repeats); ++i)
		{
			r = layout_html_headless(html, width, height, dump_json ? false : verbose, dump_depth, dump_json);
			if (!dump_json)
				platform::write_stdout(std::format("{}: {}x{} (parse+style {} us, layout {} us)\n", path, r.width,
				                                   r.height, r.parse_style_us, r.layout_us));
		}

		if (dump_json)
		{
			platform::write_stdout(r.layout_json + "\n");
			return r.height > 0 ? 0 : 12;
		}
		const auto& s = r.stats;
		platform::write_stdout(
			std::format("  nodes: {} elements, {} text, {} images, depth {}; right edge {}, {} hidden subtrees\n",
		                s.elements, s.text_nodes, s.images, s.max_depth, s.right_edge, s.hidden_subtrees));
		const auto anomalies = s.overflow_x + s.negative_x + s.zero_area_text + s.unsized_image + s.negative_size;
		if (anomalies)
		{
			platform::write_stdout(std::format(
				"  anomalies: {} overflow-x, {} negative-x, {} zero-height-text, {} unsized-image, {} negative-size\n",
				s.overflow_x, s.negative_x, s.zero_area_text, s.unsized_image, s.negative_size));
			for (const auto& a : r.anomalies) platform::write_stdout("    " + a + "\n");
		}
		else platform::write_stdout("  anomalies: none\n");
		for (const auto& line : r.box_dump) platform::write_stdout(line + "\n");
		return r.height > 0 ? 0 : 12;
	}
	// Combined self-test:
	//   1. Runs the in-process unit tests (run_tests() from core.cpp, plus the
	//      browser's own from register_shell_tests) and
	//      writes the HTML report to a temp file.
	//   2. Unless offline, synchronously fetches a handful of live pages and
	//      verifies each returns a successful HTTP response with a non-empty body.
	// Prints progress to stdout. Returns 0 on success, non-zero on failure.
	int run_self_test(const bool network)
	{
		int result = 0;
		// 1. Unit tests
		platform::write_stdout("Potato self-test: running unit tests ...\n");
		const auto report = run_tests(register_shell_tests);
		platform::write_stdout(report.text);
		// One report, replaced by each run, rather than a new temp file every time.
		const auto report_path = platform::temp_folder().combine_file(
			std::format("{}-self-test.html", core::app_file_stem()));
		if (const auto out = platform::open_file(report_path, platform::file_open_mode::create))
		{
			out->write(reinterpret_cast<const uint8_t*>(report.html.data()), report.html.size());
			out->flush();
		}
		const bool unit_failed = !report.success();
		platform::write_stdout(
			std::format("Unit tests: {} (report: {})\n", unit_failed ? "FAIL" : "PASS", report_path.str()));
		if (unit_failed) result = 10;

		const auto fetch = [](const std::string_view url) -> int
		{
			platform::write_stdout(std::format("Potato self-test: fetching {} ...\n", url));
			const auto session = platform::create_async_http_session("Potato/1.0-test");
			if (!session)
			{
				platform::write_stdout("FAIL: create_async_http_session returned null\n");
				return 1;
			}

			std::mutex mtx;
			std::condition_variable cv;
			bool done = false;
			int status_code = 0;
			std::string content_type;
			std::string error;
			size_t body_bytes = 0;
			std::string body_preview;
			platform::async_http_callbacks cb;
			cb.on_headers = [&](const int sc, std::string ct, uint64_t)
			{
				std::lock_guard lk(mtx);
				status_code = sc;
				content_type = std::move(ct);
			};
			cb.on_data = [&](const uint8_t* data, const size_t size)
			{
				std::lock_guard lk(mtx);
				body_bytes += size;
				if (body_preview.size() < 256)
				{
					const auto take = std::min<size_t>(size, 256 - body_preview.size());
					body_preview.append(reinterpret_cast<const char*>(data), take);
				}
			};
			cb.on_complete = [&]
			{
				std::lock_guard lk(mtx);
				done = true;
				cv.notify_all();
			};
			cb.on_error = [&](std::string e)
			{
				std::lock_guard lk(mtx);
				error = std::move(e);
				done = true;
				cv.notify_all();
			};

			const auto req = session->get(url, cb);
			if (!req)
			{
				platform::write_stdout("FAIL: session->get returned null\n");
				return 2;
			}
			std::unique_lock lk(mtx);
			if (!cv.wait_for(lk, std::chrono::seconds(30), [&] { return done; }))
			{
				platform::write_stdout("FAIL: request timed out after 30 seconds\n");
				req->cancel();
				return 3;
			}
			platform::write_stdout(std::format("  HTTP status: {}, content-type: {}, body: {} bytes\n", status_code,
			                                   content_type, body_bytes));
			if (!body_preview.empty())
			{
				// Replace control chars for stdout safety; show full preview.
				std::string preview;
				for (const auto c : body_preview) preview.push_back((c == '\r' || c == '\n' || c == '\t') ? ' ' : c);
				platform::write_stdout(std::format("  body preview: {}\n", preview));
			}
			// clang-format off
			if (!error.empty()) { platform::write_stdout(std::format("FAIL: {}\n", error)); return 4; }
			if (status_code < 200 || status_code >= 400) { platform::write_stdout("FAIL: unexpected HTTP status code\n"); return 5; }
			if (body_bytes == 0) { platform::write_stdout("FAIL: empty response body\n"); return 6; }
			// clang-format on
			platform::write_stdout("  PASS\n");
			return 0;
		};

		if (!network)
		{
			platform::write_stdout("Network checks skipped (offline self-test).\n");
			return result;
		}
		for (const auto url : {"http://example.com/", "https://example.com/", "https://www.google.com/",
		                       "https://en.wikipedia.org/wiki/Main_Page"})
		{
			const auto rc = fetch(url);
			if (rc != 0 && result == 0) result = rc;
		}
		return result;
	}
}

// ── App entry points ──────────────────────────────────────────────────────
int main(int argc, char** argv)
{
	core::set_app_name("Potato");
	register_chrome_icons();
	webvis::set_host(&g_host);
	potato_app app;
	return platform::run(app, argc, argv);
}

// Portable UI dispatch entry point declared in webvis.h. Forwards to the
// platform layer's task queue.
void webvis::dispatch_to_ui(std::function<void()> fn)
{
	platform::run_ui(std::move(fn));
}
