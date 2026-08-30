// core.cpp - CSS color parsing (hex/rgb/hsl/named), value_index lookups into
// semicolon-delimited tables, split_string, byte-stream charset decoding, and
// the library's host global plus the compiled-in user-agent stylesheet.

#include "pch.h"

namespace
{
	webvis::host* g_host = nullptr;
}

void webvis::set_host(host* h)
{
	g_host = h;
}

webvis::host* webvis::current_host()
{
	return g_host;
}

namespace webvis
{

	std::string empty;

	std::string::size_type find_close_bracket(const std::string& s, const std::string::size_type off, const char open_b,
	                                          const char close_b)
	{
		int cnt = 0;

		for (auto i = off; i < s.length(); i++)
		{
			if (s[i] == open_b)
			{
				cnt++;
			}
			else if (s[i] == close_b)
			{
				cnt--;
				if (!cnt)
				{
					return i;
				}
			}
		}
		return std::string::npos;
	}

	namespace
	{
		// A calc() value as a sum of terms, each in its own unit: a length mixes them freely, and only resolve_calc
		// knows what an em or a vw is.
		struct calc_sum
		{
			float number = 0;
			float percent = 0;
			float px = 0;
			float em = 0;
			float rem = 0;
			float vw = 0;
			float vh = 0;
			// Holds a length or a percentage, not only a number.
			bool dimension = false;

			void add(const calc_sum& other, const float sign)
			{
				number += sign * other.number;
				percent += sign * other.percent;
				px += sign * other.px;
				em += sign * other.em;
				rem += sign * other.rem;
				vw += sign * other.vw;
				vh += sign * other.vh;
				dimension = dimension || other.dimension;
			}

			void scale(const float factor)
			{
				number *= factor;
				percent *= factor;
				px *= factor;
				em *= factor;
				rem *= factor;
				vw *= factor;
				vh *= factor;
			}
		};

		class calc_reader
		{
			std::string_view m_text;
			size_t m_pos = 0;

			void skip_space()
			{
				while (m_pos < m_text.size() && isspace(static_cast<unsigned char>(m_text[m_pos]))) ++m_pos;
			}

			bool factor(calc_sum& out)
			{
				skip_space();
				if (m_pos >= m_text.size()) return false;

				if (m_text[m_pos] == '(' ||
				    (m_text.size() - m_pos >= 5 && nicmp(m_text.data() + m_pos, "calc(", 5) == 0))
				{
					m_pos = m_text.find('(', m_pos) + 1;
					if (!sum(out)) return false;
					skip_space();
					if (m_pos >= m_text.size() || m_text[m_pos] != ')') return false;
					++m_pos;
					return true;
				}

				const auto start = m_pos;
				if (m_text[m_pos] == '+' || m_text[m_pos] == '-') ++m_pos;
				while (m_pos < m_text.size() &&
				       (isdigit(static_cast<unsigned char>(m_text[m_pos])) || m_text[m_pos] == '.'))
					++m_pos;
				const std::string number(m_text.substr(start, m_pos - start));
				char* end = nullptr;
				const float value = strtof(number.c_str(), &end);
				if (end == number.c_str()) return false;

				const auto unit_start = m_pos;
				while (m_pos < m_text.size() &&
				       (isalpha(static_cast<unsigned char>(m_text[m_pos])) || m_text[m_pos] == '%'))
					++m_pos;
				const auto unit = m_text.substr(unit_start, m_pos - unit_start);

				out = {};
				out.dimension = !unit.empty();
				if (unit.empty()) out.number = value;
				else if (unit == "%") out.percent = value;
				else
				{
					switch (static_cast<css_units>(value_index(unit, css_units_strings, css_units_none)))
					{
					case css_units_em: out.em = value; break;
					case css_units_rem: out.rem = value; break;
					case css_units_vw: out.vw = value; break;
					case css_units_vh: out.vh = value; break;
					case css_units_vmin:
					case css_units_vmax: out.vw = value; break;
					case css_units_none: return false;
					default:
						out.px = css_length::resolve_term_to_px(value, static_cast<css_units>(
																		   value_index(unit, css_units_strings,
						                                                               css_units_none)));
						break;
					}
				}
				return true;
			}

			bool product(calc_sum& out)
			{
				if (!factor(out)) return false;
				while (true)
				{
					skip_space();
					if (m_pos >= m_text.size() || (m_text[m_pos] != '*' && m_text[m_pos] != '/')) return true;
					const bool divide = m_text[m_pos++] == '/';
					calc_sum right;
					if (!factor(right)) return false;
					// One side of a product is a plain number, and a divisor always is.
					if (divide)
					{
						if (right.dimension || right.number == 0) return false;
						out.scale(1.0f / right.number);
					}
					else if (!right.dimension)
					{
						out.scale(right.number);
					}
					else if (!out.dimension)
					{
						right.scale(out.number);
						out = right;
					}
					else return false;
				}
			}

		public:
			explicit calc_reader(const std::string_view text) : m_text(text) {}

			bool sum(calc_sum& out)
			{
				if (!product(out)) return false;
				while (true)
				{
					skip_space();
					if (m_pos >= m_text.size() || (m_text[m_pos] != '+' && m_text[m_pos] != '-')) return true;
					const float sign = m_text[m_pos++] == '-' ? -1.0f : 1.0f;
					calc_sum right;
					if (!product(right)) return false;
					out.add(right, sign);
				}
			}

			bool at_end()
			{
				skip_space();
				return m_pos >= m_text.size();
			}
		};
	}

	void css_length::parse_calc(const std::string& str)
	{
		m_is_calc = true;
		m_is_predefined = true;
		m_calc_percent = 0;
		m_calc_fixed = 0;
		m_calc_em = m_calc_rem = m_calc_vw = m_calc_vh = 0;

		const auto open = str.find('(');
		if (open == std::string::npos) return;
		const auto close = find_close_bracket(str, open);
		if (close == std::string::npos) return;

		calc_reader reader(std::string_view(str).substr(open + 1, close - open - 1));
		calc_sum value;
		if (!reader.sum(value) || !reader.at_end()) return;

		// A bare number in a length context is pixels, as the old reader took it.
		m_calc_percent = value.percent;
		m_calc_fixed = value.px + value.number + (value.em + value.rem) * 16.0f;
		m_calc_em = value.em;
		m_calc_rem = value.rem;
		m_calc_vw = value.vw;
		m_calc_vh = value.vh;
	}

	static inline const char* next_delim(const char* text, const char d)
	{
		while (*text)
		{
			if (*text == d) return text;
			text++;
		}

		return text;
	}

	static inline bool one_of(const char c, const char* chars)
	{
		while (*chars)
		{
			if (*chars == c) return true;
			chars++;
		}

		return false;
	}

	static inline const char* next_delim(const char* text, const char* delims)
	{
		while (*text)
		{
			if (one_of(*text, delims)) return text;
			text++;
		}

		return text;
	}

	int value_index(const std::string_view val, const char* strings, const int defValue, const char delim)
	{
		assert(!val.empty());
		assert(delim);

		auto idx = 0;
		auto delim_start = strings;
		auto delim_end = next_delim(strings, delim);
		const auto strings_end = strings + strlen(strings);

		while (delim_start < strings_end)
		{
			const auto delimLen = delim_end - delim_start;

			if (static_cast<size_t>(delimLen) == val.size() && nicmp(delim_start, val.data(), delimLen) == 0)
			{
				return idx;
			}

			idx++;

			delim_start = delim_end + 1;
			delim_end = next_delim(delim_start, delim);
		}

		return defValue;
	}

	bool value_in_list(const std::string_view val, const char* strings, const char delim)
	{
		return value_index(val, strings, -1, delim) >= 0;
	}

	namespace
	{
		constexpr bool is_utf8_continuation(const char b)
		{
			return (static_cast<uint8_t>(b) & 0xC0) == 0x80;
		}

		bool is_valid_utf8(const std::string_view s)
		{
			size_t i = 0;

			while (i < s.size())
			{
				const auto b = static_cast<uint8_t>(s[i]);
				size_t n;

				if (b < 0x80) n = 1;
				else if ((b & 0xE0) == 0xC0 && b >= 0xC2) n = 2;
				else if ((b & 0xF0) == 0xE0) n = 3;
				else if ((b & 0xF8) == 0xF0 && b <= 0xF4) n = 4;
				else return false;

				if (i + n > s.size()) return false;

				for (size_t k = 1; k < n; ++k)
				{
					if (!is_utf8_continuation(s[i + k])) return false;
				}

				i += n;
			}

			return true;
		}

		// Decode through the host, falling back to the raw bytes when there is no
		// host or the host does not know the label.
		bool transcode(const std::string_view bytes, const std::string_view charset, std::string& out)
		{
			const auto h = webvis::current_host();
			return h && h->transcode_to_utf8(bytes, charset, out);
		}

		// Pull the value of a `charset=` parameter out of a Content-Type header or
		// a <meta http-equiv> content attribute.
		std::string_view charset_param(const std::string_view text)
		{
			for (size_t i = 0; i + 8 <= text.size(); ++i)
			{
				if (nicmp(text.data() + i, "charset", 7) != 0) continue;

				size_t p = i + 7;
				while (p < text.size() && (text[p] == ' ' || text[p] == '\t')) ++p;
				if (p >= text.size() || text[p] != '=') continue;
				++p;
				while (p < text.size() && (text[p] == ' ' || text[p] == '\t')) ++p;

				char quote = 0;
				if (p < text.size() && (text[p] == '"' || text[p] == '\'')) quote = text[p++];

				const size_t start = p;
				while (p < text.size())
				{
					const char c = text[p];
					if (quote ? c == quote : c == ';' || c == ' ' || c == '\t' || c == '"' || c == '\'' || c == '>')
						break;
					++p;
				}

				return text.substr(start, p - start);
			}

			return {};
		}

		// Look for <meta charset=..> or <meta http-equiv=content-type content=..>
		// within the leading bytes, as the HTML spec prescribes.
		std::string_view sniff_meta_charset(const std::string_view bytes)
		{
			const auto head = bytes.substr(0, std::min<size_t>(bytes.size(), 1024));

			for (size_t i = 0; i + 6 < head.size(); ++i)
			{
				if (head[i] != '<' || nicmp(head.data() + i + 1, "meta", 4) != 0) continue;

				size_t end = head.find('>', i);
				if (end == std::string_view::npos) end = head.size();

				if (const auto cs = charset_param(head.substr(i, end - i)); !cs.empty())
				{
					return cs;
				}

				i = end;
			}

			return {};
		}
	}

	std::string decode_to_utf8(const std::string_view bytes, const std::string_view content_type)
	{
		// 1. A byte-order mark wins over everything else.
		if (bytes.size() >= 3 && memcmp(bytes.data(), "\xEF\xBB\xBF", 3) == 0)
		{
			return std::string(bytes.substr(3));
		}

		if (bytes.size() >= 2)
		{
			const auto b0 = static_cast<uint8_t>(bytes[0]);
			const auto b1 = static_cast<uint8_t>(bytes[1]);

			std::string decoded;
			if (b0 == 0xFF && b1 == 0xFE && transcode(bytes.substr(2), "utf-16le", decoded)) return decoded;
			if (b0 == 0xFE && b1 == 0xFF && transcode(bytes.substr(2), "utf-16be", decoded)) return decoded;
		}

		// 2. The transport-level charset, then the in-document declaration.
		auto charset = charset_param(content_type);
		if (charset.empty()) charset = sniff_meta_charset(bytes);

		if (!charset.empty())
		{
			// An unrecognised label falls through to the heuristic below.
			std::string decoded;
			if (transcode(bytes, charset, decoded)) return decoded;
		}

		// 3. Nothing usable declared: trust the bytes if they are valid UTF-8,
		// otherwise fall back to the de-facto legacy default.
		if (is_valid_utf8(bytes)) return std::string(bytes);

		std::string decoded;
		if (transcode(bytes, "windows-1252", decoded)) return decoded;
		return std::string(bytes);
	}

	std::vector<std::string> split_string(const std::string& strings, const char delim)
	{
		const char delims[2] = {delim, 0};
		return split_string(strings, delims, "\"'");
	}

	// A delimiter inside quotes or inside a parenthesised group never splits. CSS
	// values rely on both: `url(data:image/svg+xml;base64,..)` carries the
	// declaration separator, and `margin: calc(1px + 2px) 0` carries the value
	// separator.
	std::vector<std::string> split_string(const std::string& strings, const char* delims, const char* quote)
	{
		std::vector<std::string> results;

		if (strings.empty()) return results;

		if (strings.find_first_not_of(delims) == std::string::npos)
		{
			results.push_back(strings);
			return results;
		}

		char quote_char = 0;
		int depth = 0;
		std::string current;

		for (const auto c : strings)
		{
			if (quote_char)
			{
				current += c;
				if (c == quote_char) quote_char = 0;
				continue;
			}

			if (one_of(c, quote))
			{
				quote_char = c;
				current += c;
				continue;
			}

			if (c == '(') ++depth;
			else if (c == ')' && depth) --depth;

			if (depth || !one_of(c, delims))
			{
				current += c;
				continue;
			}

			current = trimmed(current);
			if (!current.empty()) results.push_back(current);
			current.clear();
		}

		current = trimmed(current);
		if (!current.empty()) results.push_back(current);

		return results;
	}

	struct def_color
	{
		const char* name;
		const char* rgb;
	};

	static def_color g_def_colors[] = {
		{"transparent", "rgba(0, 0, 0, 0)"},
		{"AliceBlue", "#F0F8FF"},
		{"AntiqueWhite", "#FAEBD7"},
		{"Aqua", "#00FFFF"},
		{"Aquamarine", "#7FFFD4"},
		{"Azure", "#F0FFFF"},
		{"Beige", "#F5F5DC"},
		{"Bisque", "#FFE4C4"},
		{"Black", "#000000"},
		{"BlanchedAlmond", "#FFEBCD"},
		{"Blue", "#0000FF"},
		{"BlueViolet", "#8A2BE2"},
		{"Brown", "#A52A2A"},
		{"BurlyWood", "#DEB887"},
		{"CadetBlue", "#5F9EA0"},
		{"Chartreuse", "#7FFF00"},
		{"Chocolate", "#D2691E"},
		{"Coral", "#FF7F50"},
		{"CornflowerBlue", "#6495ED"},
		{"Cornsilk", "#FFF8DC"},
		{"Crimson", "#DC143C"},
		{"Cyan", "#00FFFF"},
		{"DarkBlue", "#00008B"},
		{"DarkCyan", "#008B8B"},
		{"DarkGoldenRod", "#B8860B"},
		{"DarkGray", "#A9A9A9"},
		{"DarkGrey", "#A9A9A9"},
		{"DarkGreen", "#006400"},
		{"DarkKhaki", "#BDB76B"},
		{"DarkMagenta", "#8B008B"},
		{"DarkOliveGreen", "#556B2F"},
		{"Darkorange", "#FF8C00"},
		{"DarkOrchid", "#9932CC"},
		{"DarkRed", "#8B0000"},
		{"DarkSalmon", "#E9967A"},
		{"DarkSeaGreen", "#8FBC8F"},
		{"DarkSlateBlue", "#483D8B"},
		{"DarkSlateGray", "#2F4F4F"},
		{"DarkSlateGrey", "#2F4F4F"},
		{"DarkTurquoise", "#00CED1"},
		{"DarkViolet", "#9400D3"},
		{"DeepPink", "#FF1493"},
		{"DeepSkyBlue", "#00BFFF"},
		{"DimGray", "#696969"},
		{"DimGrey", "#696969"},
		{"DodgerBlue", "#1E90FF"},
		{"FireBrick", "#B22222"},
		{"FloralWhite", "#FFFAF0"},
		{"ForestGreen", "#228B22"},
		{"Fuchsia", "#FF00FF"},
		{"Gainsboro", "#DCDCDC"},
		{"GhostWhite", "#F8F8FF"},
		{"Gold", "#FFD700"},
		{"GoldenRod", "#DAA520"},
		{"Gray", "#808080"},
		{"Grey", "#808080"},
		{"Green", "#008000"},
		{"GreenYellow", "#ADFF2F"},
		{"HoneyDew", "#F0FFF0"},
		{"HotPink", "#FF69B4"},
		{"Ivory", "#FFFFF0"},
		{"Khaki", "#F0E68C"},
		{"Lavender", "#E6E6FA"},
		{"LavenderBlush", "#FFF0F5"},
		{"LawnGreen", "#7CFC00"},
		{"LemonChiffon", "#FFFACD"},
		{"LightBlue", "#ADD8E6"},
		{"LightCoral", "#F08080"},
		{"LightCyan", "#E0FFFF"},
		{"LightGoldenRodYellow", "#FAFAD2"},
		{"LightGray", "#D3D3D3"},
		{"LightGrey", "#D3D3D3"},
		{"LightGreen", "#90EE90"},
		{"LightPink", "#FFB6C1"},
		{"LightSalmon", "#FFA07A"},
		{"LightSeaGreen", "#20B2AA"},
		{"LightSkyBlue", "#87CEFA"},
		{"LightSlateGray", "#778899"},
		{"LightSlateGrey", "#778899"},
		{"LightSteelBlue", "#B0C4DE"},
		{"LightYellow", "#FFFFE0"},
		{"Lime", "#00FF00"},
		{"LimeGreen", "#32CD32"},
		{"Linen", "#FAF0E6"},
		{"Magenta", "#FF00FF"},
		{"Maroon", "#800000"},
		{"MediumAquaMarine", "#66CDAA"},
		{"MediumBlue", "#0000CD"},
		{"MediumOrchid", "#BA55D3"},
		{"MediumPurple", "#9370D8"},
		{"MediumSeaGreen", "#3CB371"},
		{"MediumSlateBlue", "#7B68EE"},
		{"MediumSpringGreen", "#00FA9A"},
		{"MediumTurquoise", "#48D1CC"},
		{"MediumVioletRed", "#C71585"},
		{"MidnightBlue", "#191970"},
		{"MintCream", "#F5FFFA"},
		{"MistyRose", "#FFE4E1"},
		{"Moccasin", "#FFE4B5"},
		{"NavajoWhite", "#FFDEAD"},
		{"Navy", "#000080"},
		{"OldLace", "#FDF5E6"},
		{"Olive", "#808000"},
		{"OliveDrab", "#6B8E23"},
		{"Orange", "#FFA500"},
		{"OrangeRed", "#FF4500"},
		{"Orchid", "#DA70D6"},
		{"PaleGoldenRod", "#EEE8AA"},
		{"PaleGreen", "#98FB98"},
		{"PaleTurquoise", "#AFEEEE"},
		{"PaleVioletRed", "#D87093"},
		{"PapayaWhip", "#FFEFD5"},
		{"PeachPuff", "#FFDAB9"},
		{"Peru", "#CD853F"},
		{"Pink", "#FFC0CB"},
		{"Plum", "#DDA0DD"},
		{"PowderBlue", "#B0E0E6"},
		{"Purple", "#800080"},
		{"Red", "#FF0000"},
		{"RosyBrown", "#BC8F8F"},
		{"RoyalBlue", "#4169E1"},
		{"SaddleBrown", "#8B4513"},
		{"Salmon", "#FA8072"},
		{"SandyBrown", "#F4A460"},
		{"SeaGreen", "#2E8B57"},
		{"SeaShell", "#FFF5EE"},
		{"Sienna", "#A0522D"},
		{"Silver", "#C0C0C0"},
		{"SkyBlue", "#87CEEB"},
		{"SlateBlue", "#6A5ACD"},
		{"SlateGray", "#708090"},
		{"SlateGrey", "#708090"},
		{"Snow", "#FFFAFA"},
		{"SpringGreen", "#00FF7F"},
		{"SteelBlue", "#4682B4"},
		{"Tan", "#D2B48C"},
		{"Teal", "#008080"},
		{"Thistle", "#D8BFD8"},
		{"Tomato", "#FF6347"},
		{"Turquoise", "#40E0D0"},
		{"Violet", "#EE82EE"},
		{"Wheat", "#F5DEB3"},
		{"White", "#FFFFFF"},
		{"WhiteSmoke", "#F5F5F5"},
		{"Yellow", "#FFFF00"},
		{"YellowGreen", "#9ACD32"},
		{nullptr, nullptr},
	};

	static std::map<const char*, web_color, ltstr> colorMap;

	static bool can_parse(const char* str)
	{
		return str != nullptr && (str[0] == '#' || nicmp(str, "rgb", 3) == 0 || nicmp(str, "hsl", 3) == 0);
	}

	static web_color parse_rgb(const char* str)
	{
		web_color result;

		if (str[0] == '#')
		{
			char red[3] = {0};
			char green[3] = {0};
			char blue[3] = {0};
			char alpha[3] = {0};

			const auto len = strlen(str + 1);

			if (len == 3)
			{
				red[0] = str[1];
				red[1] = str[1];
				green[0] = str[2];
				green[1] = str[2];
				blue[0] = str[3];
				blue[1] = str[3];
			}
			else if (len == 4)
			{
				red[0] = str[1];
				red[1] = str[1];
				green[0] = str[2];
				green[1] = str[2];
				blue[0] = str[3];
				blue[1] = str[3];
				alpha[0] = str[4];
				alpha[1] = str[4];
			}
			else if (len == 6)
			{
				red[0] = str[1];
				red[1] = str[2];
				green[0] = str[3];
				green[1] = str[4];
				blue[0] = str[5];
				blue[1] = str[6];
			}
			else if (len == 8)
			{
				red[0] = str[1];
				red[1] = str[2];
				green[0] = str[3];
				green[1] = str[4];
				blue[0] = str[5];
				blue[1] = str[6];
				alpha[0] = str[7];
				alpha[1] = str[8];
			}

			result.red = static_cast<byte>(safe_stol(red, 16));
			result.green = static_cast<byte>(safe_stol(green, 16));
			result.blue = static_cast<byte>(safe_stol(blue, 16));

			if (alpha[0])
			{
				result.alpha = static_cast<byte>(safe_stol(alpha, 16));
			}
		}
		else if (!nicmp(str, "rgb", 3))
		{
			std::string s = str;
			auto pos = s.find('(');

			if (pos != std::string::npos)
			{
				s.erase(s.begin(), s.begin() + pos + 1);
			}

			pos = s.find_last_of(')');

			if (pos != std::string::npos)
			{
				s.erase(s.begin() + pos, s.end());
			}

			const auto tokens = split_string(s, ", \t/");

			auto parse_channel = [](const std::string& tok) -> byte
			{
				if (!tok.empty() && tok.back() == '%')
				{
					char* end = nullptr;
					const auto pct = strtof(tok.c_str(), &end);
					return static_cast<byte>(clamp(static_cast<int>(pct * 255.0f / 100.0f), 0, 255));
				}
				return static_cast<byte>(clamp(safe_stoi(tok), 0, 255));
			};

			auto parse_alpha = [](const std::string& tok) -> byte
			{
				char* end = nullptr;
				const auto a = strtof(tok.c_str(), &end);
				if (!tok.empty() && tok.back() == '%')
					return static_cast<byte>(clamp(static_cast<int>(a * 255.0f / 100.0f), 0, 255));
				return static_cast<byte>(clamp(static_cast<int>(a * 255.0f), 0, 255));
			};

			if (tokens.size() >= 1) result.red = parse_channel(tokens[0]);
			if (tokens.size() >= 2) result.green = parse_channel(tokens[1]);
			if (tokens.size() >= 3) result.blue = parse_channel(tokens[2]);
			if (tokens.size() >= 4)
			{
				result.alpha = parse_alpha(tokens[3]);
			}
		}
		else if (!nicmp(str, "hsl", 3))
		{
			std::string s = str;
			auto pos = s.find('(');

			if (pos != std::string::npos)
			{
				s.erase(s.begin(), s.begin() + pos + 1);
			}

			pos = s.find_last_of(')');

			if (pos != std::string::npos)
			{
				s.erase(s.begin() + pos, s.end());
			}

			const auto tokens = split_string(s, ", \t");

			if (tokens.size() >= 3)
			{
				char* end = nullptr;
				float h = strtof(tokens[0].c_str(), &end);
				float sat = strtof(tokens[1].c_str(), &end) / 100.0f;
				float lit = strtof(tokens[2].c_str(), &end) / 100.0f;

				h = fmodf(h, 360.0f);
				if (h < 0) h += 360.0f;
				sat = std::max(0.0f, std::min(1.0f, sat));
				lit = std::max(0.0f, std::min(1.0f, lit));

				auto hue2rgb = [](const float p, const float q, float t) -> float
				{
					if (t < 0.0f) t += 1.0f;
					if (t > 1.0f) t -= 1.0f;
					if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
					if (t < 1.0f / 2.0f) return q;
					if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
					return p;
				};

				if (sat == 0.0f)
				{
					result.red = result.green = result.blue = static_cast<byte>(lit * 255.0f);
				}
				else
				{
					const float q = lit < 0.5f ? lit * (1.0f + sat) : lit + sat - lit * sat;
					const float p = 2.0f * lit - q;
					const float hNorm = h / 360.0f;
					result.red = static_cast<byte>(hue2rgb(p, q, hNorm + 1.0f / 3.0f) * 255.0f);
					result.green = static_cast<byte>(hue2rgb(p, q, hNorm) * 255.0f);
					result.blue = static_cast<byte>(hue2rgb(p, q, hNorm - 1.0f / 3.0f) * 255.0f);
				}

				if (tokens.size() >= 4)
				{
					const auto& tok = tokens[3];
					const auto a = strtof(tok.c_str(), &end);
					if (!tok.empty() && tok.back() == '%')
						result.alpha = static_cast<byte>(clamp(static_cast<int>(a * 255.0f / 100.0f), 0, 255));
					else result.alpha = static_cast<byte>(clamp(static_cast<int>(a * 255.0f), 0, 255));
				}
			}
		}

		return result;
	}

	static void load_names()
	{
		for (int i = 0; g_def_colors[i].name; i++)
		{
			colorMap[g_def_colors[i].name] = parse_rgb(g_def_colors[i].rgb);
		}
	}

	web_color web_color::from_string(const char* str)
	{
		web_color result;

		if (str)
		{
			if (can_parse(str))
			{
				result = parse_rgb(str);
			}
			else
			{
				if (colorMap.empty())
				{
					load_names();
				}

				const auto found = colorMap.find(str);

				if (found != colorMap.end())
				{
					result = found->second;
				}
			}
		}

		return result;
	}

	bool web_color::is_color(const char* str)
	{
		if (can_parse(str))
		{
			return true;
		}

		if (colorMap.empty())
		{
			load_names();
		}

		return colorMap.contains(str);
	}

	static void should_find_value_index()
	{
		const auto index = value_index("table-column", style_display_strings, display_inline);
		should::equal(8, index);
	}

	static void should_pass_css_size()
	{
		css_length sz;
		sz.fromString("2em", font_size_strings);

		should::equal(2, static_cast<int>(sz.val()));
		should::equal(css_units_em, sz.units());
	}

	test_run_result run_tests(const std::function<void(tests&)>& register_more)
	{
		tests tests;

		tests.register_test("Should find value index", should_find_value_index);
		tests.register_test("Should pass css size", should_pass_css_size);
		register_scanner_tests(tests);
		register_style_tests(tests);
		register_layout_tests(tests);
		if (register_more) register_more(tests);

		return tests.run_tests();
	}

} // namespace webvis
