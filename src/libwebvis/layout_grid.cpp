// layout_grid.cpp - The grid formatting context. An explicit grid comes from grid-template-columns, -rows and
// -areas; items are placed by line number, span or area name, and the rest auto-placed in row order; tracks are
// sized from lengths, percentages, fr, auto, min-content, max-content, minmax() and repeat() with a count.
// Named lines, dense packing, subgrid and the auto-fill and auto-fit repeats (taken as one repetition) are not
// supported.

#include "pch.h"
#include "layout_box.h"
#include "document.h"

namespace webvis
{
	namespace
	{
		enum class breadth_kind
		{
			length, // a length, percentage or calc()
			fr,
			auto_size,
			min_content,
			max_content,
		};

		struct track_breadth
		{
			breadth_kind kind = breadth_kind::auto_size;
			float fr = 0;
			css_length length;
		};

		struct track_size
		{
			track_breadth min;
			track_breadth max;
		};

		struct grid_track
		{
			track_size size;
			int base = 0;
			// How far the track may grow before free space goes to the fr tracks; -1 for unlimited.
			int limit = 0;
			int position = 0;

			bool is_flexible() const { return size.max.kind == breadth_kind::fr; }

			bool is_intrinsic() const
			{
				return size.min.kind == breadth_kind::auto_size || size.min.kind == breadth_kind::min_content ||
				       size.min.kind == breadth_kind::max_content || size.max.kind == breadth_kind::auto_size ||
				       size.max.kind == breadth_kind::min_content || size.max.kind == breadth_kind::max_content;
			}
		};

		// A row and column span in grid coordinates, zero-based with exclusive ends.
		struct grid_rect
		{
			int row_start = 0;
			int row_end = 0;
			int column_start = 0;
			int column_end = 0;
		};

		struct grid_item
		{
			layout_box* el = nullptr;
			grid_rect area;
			int min_content = -1;
			int max_content = -1;
		};

		// One edge of an item's placement: "auto", a line number, "span n" or a name.
		struct grid_line
		{
			enum class kind
			{
				automatic,
				line,
				span,
				name,
			};

			kind type = kind::automatic;
			int number = 0;
			std::string name;
		};

		grid_line parse_line(const std::string& text)
		{
			grid_line result;
			// Area names are case-sensitive; the keywords are not.
			const auto value = trimmed(text);
			if (value.empty() || is_equal(value, "auto")) return result;

			const auto tokens = split_string(value, ' ');
			if (!tokens.empty() && is_equal(tokens[0], "span"))
			{
				result.type = grid_line::kind::span;
				result.number = tokens.size() > 1 ? std::max(1, safe_stoi(tokens[1], 1)) : 1;
				return result;
			}

			char* end = nullptr;
			const auto number = std::strtol(value.c_str(), &end, 10);
			if (end != value.c_str() && *end == 0)
			{
				if (number == 0) return result;
				result.type = grid_line::kind::line;
				result.number = static_cast<int>(number);
				return result;
			}

			result.type = grid_line::kind::name;
			result.name = value;
			return result;
		}

		track_breadth parse_breadth(const std::string& token)
		{
			track_breadth result;
			const auto value = trim_lower(token);
			if (value == "auto" || value.empty()) result.kind = breadth_kind::auto_size;
			else if (value == "min-content") result.kind = breadth_kind::min_content;
			else if (value == "max-content") result.kind = breadth_kind::max_content;
			else if (value.size() > 2 && value.ends_with("fr") && !value.starts_with("calc"))
			{
				result.kind = breadth_kind::fr;
				result.fr = std::max(0.0f, safe_stof(value.substr(0, value.size() - 2), 1.0f));
			}
			else
			{
				result.kind = breadth_kind::length;
				result.length.fromString(value);
				if (result.length.is_predefined()) result.kind = breadth_kind::auto_size;
			}
			return result;
		}

		track_size parse_track_size(const std::string& token)
		{
			track_size result;
			const auto value = trim_lower(token);
			const auto function_args = [&](const size_t name_length)
			{
				const auto close = value.rfind(')');
				return split_string(value.substr(name_length,
				                                 close == std::string::npos ? std::string::npos : close - name_length),
				                    ',');
			};

			if (value.starts_with("minmax("))
			{
				const auto args = function_args(7);
				if (args.size() == 2)
				{
					result.min = parse_breadth(args[0]);
					result.max = parse_breadth(args[1]);
					// A flexible minimum is not allowed; it behaves as auto.
					if (result.min.kind == breadth_kind::fr) result.min.kind = breadth_kind::auto_size;
				}
				return result;
			}
			if (value.starts_with("fit-content("))
			{
				const auto args = function_args(12);
				result.min.kind = breadth_kind::auto_size;
				if (!args.empty()) result.max = parse_breadth(args[0]);
				return result;
			}

			result.max = parse_breadth(value);
			// "1fr" is minmax(auto, 1fr).
			result.min = result.max.kind == breadth_kind::fr ? track_breadth{} : result.max;
			return result;
		}

		// A track list, its line names dropped and repeat() with a count expanded.
		std::vector<track_size> parse_track_list(std::string text)
		{
			std::vector<track_size> result;
			for (auto open = text.find('['); open != std::string::npos; open = text.find('['))
			{
				const auto close = text.find(']', open);
				text.erase(open, close == std::string::npos ? std::string::npos : close - open + 1);
			}
			const auto value = trim_lower(text);
			if (value.empty() || value == "none") return result;

			for (const auto& token : split_string(value, ' '))
			{
				if (token.empty()) continue;
				if (token.starts_with("repeat("))
				{
					const auto close = token.rfind(')');
					const auto inner = token.substr(7, close == std::string::npos ? std::string::npos : close - 7);
					const auto comma = inner.find(',');
					if (comma == std::string::npos) continue;
					// auto-fill and auto-fit repeat as often as fits; once is the nearest without measuring.
					const int count = std::clamp(safe_stoi(inner.substr(0, comma), 1), 1, 1000);
					const auto repeated = parse_track_list(inner.substr(comma + 1));
					for (int i = 0; i < count; ++i) result.insert(result.end(), repeated.begin(), repeated.end());
				}
				else
				{
					result.push_back(parse_track_size(token));
				}
			}
			return result;
		}

		// "'a a' 'b c'": each named area's rectangle, and the rows and columns the strings span.
		std::map<std::string, grid_rect> parse_areas(const std::string& text, int& rows, int& columns)
		{
			std::map<std::string, grid_rect> areas;
			rows = 0;
			columns = 0;
			if (text.empty() || text == "none") return areas;

			size_t pos = 0;
			while ((pos = text.find_first_of("\"'", pos)) != std::string::npos)
			{
				const auto quote = text[pos];
				const auto end = text.find(quote, pos + 1);
				if (end == std::string::npos) break;
				const auto names = split_string(text.substr(pos + 1, end - pos - 1), ' ');
				int column = 0;
				for (const auto& name : names)
				{
					if (name.empty()) continue;
					if (name.find_first_not_of('.') != std::string::npos)
					{
						auto [it, added] = areas.try_emplace(name, grid_rect{rows, rows + 1, column, column + 1});
						if (!added)
						{
							it->second.row_start = std::min(it->second.row_start, rows);
							it->second.row_end = std::max(it->second.row_end, rows + 1);
							it->second.column_start = std::min(it->second.column_start, column);
							it->second.column_end = std::max(it->second.column_end, column + 1);
						}
					}
					++column;
				}
				columns = std::max(columns, column);
				++rows;
				pos = end + 1;
			}
			return areas;
		}

		// Resolves one axis of a placement to a start and end line, or to a span to auto-place.
		bool resolve_axis(const grid_line& start, const grid_line& end, const int explicit_tracks,
		                  const std::map<std::string, grid_rect>& areas, const bool rows, int& out_start, int& out_end,
		                  int& span)
		{
			const auto named = [&](const std::string& name, const bool is_start, int& line)
			{
				auto key = name;
				auto want_start = is_start;
				if (key.ends_with("-start"))
				{
					key.resize(key.size() - 6);
					want_start = true;
				}
				else if (key.ends_with("-end"))
				{
					key.resize(key.size() - 4);
					want_start = false;
				}
				const auto it = areas.find(key);
				if (it == areas.end()) return false;
				const auto& r = it->second;
				line = rows ? (want_start ? r.row_start : r.row_end) : (want_start ? r.column_start : r.column_end);
				return true;
			};
			const auto definite = [&](const grid_line& edge, const bool is_start, int& line)
			{
				if (edge.type == grid_line::kind::line)
				{
					line = edge.number > 0 ? edge.number - 1 : std::max(0, explicit_tracks + 1 + edge.number);
					return true;
				}
				if (edge.type == grid_line::kind::name) return named(edge.name, is_start, line);
				return false;
			};

			int s = 0;
			int e = 0;
			const bool has_start = definite(start, true, s);
			const bool has_end = definite(end, false, e);
			span = std::max(start.type == grid_line::kind::span ? start.number : 1,
			                end.type == grid_line::kind::span ? end.number : 1);

			if (has_start && has_end)
			{
				if (e < s) std::swap(s, e);
				if (e == s) e = s + 1;
			}
			else if (has_start) e = s + (end.type == grid_line::kind::span ? end.number : 1);
			else if (has_end)
			{
				s = std::max(0, e - (start.type == grid_line::kind::span ? start.number : 1));
				if (e <= s) e = s + 1;
			}
			else return false;

			out_start = s;
			out_end = e;
			return true;
		}

		// Cells already taken, growing by rows as items are placed.
		class occupancy
		{
			std::vector<std::vector<bool>> m_cells;
			int m_columns;

		public:
			explicit occupancy(const int columns) : m_columns(columns) {}

			int columns() const { return m_columns; }

			bool is_free(const int row, const int column, const int rows, const int columns)
			{
				if (column + columns > m_columns) return false;
				for (int r = row; r < row + rows; ++r)
				{
					if (r >= static_cast<int>(m_cells.size())) return true;
					for (int c = column; c < column + columns; ++c)
						if (m_cells[r][c]) return false;
				}
				return true;
			}

			void take(const grid_rect& area)
			{
				while (static_cast<int>(m_cells.size()) < area.row_end) m_cells.emplace_back(m_columns, false);
				for (int r = area.row_start; r < area.row_end; ++r)
					for (int c = area.column_start; c < area.column_end && c < m_columns; ++c) m_cells[r][c] = true;
			}
		};

		// Sizes tracks to fit what lies in them and share the free space, as the CSS Grid track sizing algorithm
		// does: intrinsic minimums, growth up to their limits, the rest to the fr tracks, else stretched autos.
		void size_tracks(std::vector<grid_track>& tracks, const int available, const bool definite, const int gap)
		{
			const int count = static_cast<int>(tracks.size());
			if (!count) return;
			const int gaps = gap * (count - 1);

			if (definite)
			{
				int used = gaps;
				for (const auto& track : tracks) used += track.base;
				int free = available - used;

				// Grow the tracks with room below their limit, equally, until free space or room runs out.
				while (free > 0)
				{
					std::vector<grid_track*> growable;
					for (auto& track : tracks)
						if (!track.is_flexible() && (track.limit < 0 || track.base < track.limit))
							growable.push_back(&track);
					if (growable.empty()) break;
					const int share = std::max(1, free / static_cast<int>(growable.size()));
					int given = 0;
					for (auto* track : growable)
					{
						if (free - given <= 0) break;
						const int room = track->limit < 0 ? share : std::min(share, track->limit - track->base);
						const int add = std::min(room, free - given);
						track->base += add;
						given += add;
					}
					if (given == 0) break;
					free -= given;
				}

				float total_fr = 0;
				for (const auto& track : tracks)
					if (track.is_flexible()) total_fr += track.size.max.fr;

				if (total_fr > 0 && free > 0)
				{
					// A track whose base already exceeds its share keeps its base and leaves the sharing.
					std::vector<bool> inflexible(count, false);
					int leftover = free;
					for (const auto& track : tracks)
						if (track.is_flexible()) leftover += track.base;
					float fr_size = 0;
					for (int pass = 0; pass < count; ++pass)
					{
						float share_fr = 0;
						int share_space = leftover;
						for (int i = 0; i < count; ++i)
						{
							if (!tracks[i].is_flexible()) continue;
							if (inflexible[i]) share_space -= tracks[i].base;
							else share_fr += tracks[i].size.max.fr;
						}
						fr_size = share_fr > 0 ? static_cast<float>(std::max(0, share_space)) / std::max(1.0f, share_fr)
						                       : 0;
						bool changed = false;
						for (int i = 0; i < count; ++i)
						{
							if (tracks[i].is_flexible() && !inflexible[i] &&
							    static_cast<float>(tracks[i].base) > fr_size * tracks[i].size.max.fr)
							{
								inflexible[i] = true;
								changed = true;
							}
						}
						if (!changed) break;
					}
					for (int i = 0; i < count; ++i)
						if (tracks[i].is_flexible() && !inflexible[i])
							tracks[i].base = std::max(tracks[i].base, round_f(fr_size * tracks[i].size.max.fr));
				}
				else if (total_fr <= 0 && free > 0)
				{
					// With no fr track the auto tracks stretch to fill the container.
					std::vector<grid_track*> autos;
					for (auto& track : tracks)
						if (track.size.max.kind == breadth_kind::auto_size) autos.push_back(&track);
					for (size_t i = 0; i < autos.size(); ++i)
						autos[i]->base += free / static_cast<int>(autos.size()) +
						                  (static_cast<int>(i) < free % static_cast<int>(autos.size()) ? 1 : 0);
				}
			}
			else
			{
				// An indefinite axis: each track at its limit, the fr tracks at the size their content asks of one fr.
				float fr_size = 0;
				for (const auto& track : tracks)
					if (track.is_flexible() && track.size.max.fr > 0)
						fr_size = std::max(fr_size, static_cast<float>(track.base) / track.size.max.fr);
				for (auto& track : tracks)
				{
					if (track.is_flexible()) track.base = std::max(track.base, round_f(fr_size * track.size.max.fr));
					else if (track.limit > track.base) track.base = track.limit;
				}
			}

			int position = 0;
			for (auto& track : tracks)
			{
				track.position = position;
				position += track.base + gap;
			}
		}

		int tracks_extent(const std::vector<grid_track>& tracks)
		{
			if (tracks.empty()) return 0;
			return tracks.back().position + tracks.back().base - tracks.front().position;
		}

		int span_extent(const std::vector<grid_track>& tracks, const int start, const int end)
		{
			if (start >= end || end > static_cast<int>(tracks.size())) return 0;
			return tracks[end - 1].position + tracks[end - 1].base - tracks[start].position;
		}
	}

	int layout_box::layout_grid(const int content_width)
	{
		const auto& cs = computed();
		const auto gap_of = [&](const css_length& gap, const int base)
		{
			return gap.is_predefined() ? 0 : std::max(0, gap.calc_percent(base));
		};

		int definite_height = 0;
		const bool height_definite = get_predefined_height(definite_height) && definite_height > 0;
		const int column_gap = gap_of(cs.column_gap, content_width);
		const int row_gap = gap_of(cs.row_gap, height_definite ? definite_height : 0);

		int area_rows = 0;
		int area_columns = 0;
		const auto areas = parse_areas(cs.grid_template_areas, area_rows, area_columns);
		auto column_sizes = parse_track_list(cs.grid_template_columns);
		auto row_sizes = parse_track_list(cs.grid_template_rows);
		const auto auto_columns = parse_track_list(cs.grid_auto_columns);
		const auto auto_rows = parse_track_list(cs.grid_auto_rows);
		const int explicit_columns = std::max(static_cast<int>(column_sizes.size()), area_columns);
		const int explicit_rows = std::max(static_cast<int>(row_sizes.size()), area_rows);

		// Items: the in-flow children. Text runs and positioned children take no cell.
		std::vector<grid_item> items;
		std::vector<grid_item*> pending;
		for (const auto& child : m_children)
		{
			if (child->is_text_node() || child->get_display() == display_none || child->m_skip) continue;
			const auto position = child->get_element_position();
			if (position == element_position_absolute || position == element_position_fixed)
			{
				child->render(0, 0, content_width);
				continue;
			}
			grid_item item;
			item.el = child.get();
			items.push_back(item);
		}

		// Definite placements first; the columns grow to hold any placed outside the explicit grid.
		int columns = std::max(1, explicit_columns);
		struct placement
		{
			bool row_definite = false;
			bool column_definite = false;
			int row_span = 1;
			int column_span = 1;
		};
		std::vector<placement> placements(items.size());
		for (size_t i = 0; i < items.size(); ++i)
		{
			auto* el = items[i].el;
			const auto& item_style = el->computed();
			const auto row_start = parse_line(item_style.grid_row_start);
			const auto row_end = parse_line(item_style.grid_row_end);
			const auto column_start = parse_line(item_style.grid_column_start);
			const auto column_end = parse_line(item_style.grid_column_end);
			auto& p = placements[i];
			auto& area = items[i].area;
			p.row_definite = resolve_axis(row_start, row_end, explicit_rows, areas, true, area.row_start, area.row_end,
			                              p.row_span);
			p.column_definite = resolve_axis(column_start, column_end, explicit_columns, areas, false,
			                                 area.column_start, area.column_end, p.column_span);
			if (p.column_definite) columns = std::max(columns, area.column_end);
			else columns = std::max(columns, p.column_span);
		}

		occupancy cells(columns);
		for (size_t i = 0; i < items.size(); ++i)
			if (placements[i].row_definite && placements[i].column_definite) cells.take(items[i].area);

		// Items locked to a row take the first columns free in it.
		for (size_t i = 0; i < items.size(); ++i)
		{
			auto& p = placements[i];
			if (!p.row_definite || p.column_definite) continue;
			auto& area = items[i].area;
			int column = 0;
			while (column + p.column_span < columns &&
			       !cells.is_free(area.row_start, column, area.row_end - area.row_start, p.column_span))
				++column;
			area.column_start = column;
			area.column_end = column + p.column_span;
			cells.take(area);
		}

		// The rest flow in row order from a cursor, as grid-auto-flow: row places them.
		int cursor_row = 0;
		int cursor_column = 0;
		for (size_t i = 0; i < items.size(); ++i)
		{
			auto& p = placements[i];
			if (p.row_definite) continue;
			auto& area = items[i].area;
			if (p.column_definite)
			{
				if (area.column_start < cursor_column) ++cursor_row;
				int row = cursor_row;
				while (!cells.is_free(row, area.column_start, p.row_span, area.column_end - area.column_start)) ++row;
				area.row_start = row;
				area.row_end = row + p.row_span;
				cursor_row = row;
				cursor_column = area.column_end;
			}
			else
			{
				int row = cursor_row;
				int column = cursor_column;
				while (true)
				{
					if (column + p.column_span > columns)
					{
						++row;
						column = 0;
						continue;
					}
					if (cells.is_free(row, column, p.row_span, p.column_span)) break;
					++column;
				}
				area = {row, row + p.row_span, column, column + p.column_span};
				cursor_row = row;
				cursor_column = area.column_end;
			}
			cells.take(area);
		}

		int rows = std::max(1, explicit_rows);
		for (const auto& item : items) rows = std::max(rows, item.area.row_end);

		const auto make_tracks =
			[](const std::vector<track_size>& sizes, const std::vector<track_size>& implicit, const int count)
		{
			std::vector<grid_track> tracks(count);
			for (int i = 0; i < count; ++i)
			{
				if (i < static_cast<int>(sizes.size())) tracks[i].size = sizes[i];
				else if (!implicit.empty()) tracks[i].size = implicit[(i - sizes.size()) % implicit.size()];
			}
			return tracks;
		};
		auto column_tracks = make_tracks(column_sizes, auto_columns, columns);
		auto row_tracks = make_tracks(row_sizes, auto_rows, rows);

		// A track's fixed breadths, against the container's size on that axis.
		const auto resolve = [&](const track_breadth& breadth, const int base) -> std::optional<int>
		{
			if (breadth.kind != breadth_kind::length) return std::nullopt;
			if (breadth.length.has_percent() && base <= 0) return std::nullopt;
			auto length = breadth.length;
			return std::max(0, m_doc.cvt_units(length, computed().font_size, base));
		};
		const auto init_tracks = [&](std::vector<grid_track>& tracks, const int base)
		{
			for (auto& track : tracks)
			{
				const auto min = resolve(track.size.min, base);
				const auto max = resolve(track.size.max, base);
				track.base = min.value_or(0);
				track.limit = track.is_flexible() ? track.base : max ? std::max(*max, track.base) : track.base;
			}
		};

		// Columns: the min- and max-content of the items in intrinsic tracks set their bases and limits.
		init_tracks(column_tracks, content_width);
		const auto measure = [&](grid_item& item)
		{
			if (item.min_content < 0)
			{
				item.min_content = item.el->measure(1);
				item.max_content = std::max(item.min_content, item.el->render(0, 0, std::max(1, content_width)));
			}
		};
		for (auto& item : items)
		{
			const int start = item.area.column_start;
			const int end = std::min(item.area.column_end, columns);
			bool intrinsic = false;
			for (int c = start; c < end; ++c) intrinsic = intrinsic || column_tracks[c].is_intrinsic();
			if (!intrinsic || end <= start) continue;
			measure(item);
			if (end - start == 1)
			{
				auto& track = column_tracks[start];
				const auto& size = track.size;
				const bool min_by_content = size.min.kind == breadth_kind::auto_size ||
				                            size.min.kind == breadth_kind::min_content ||
				                            size.min.kind == breadth_kind::max_content;
				if (min_by_content)
					track.base = std::max(track.base, size.min.kind == breadth_kind::max_content ? item.max_content
					                                                                             : item.min_content);
				if (size.max.kind == breadth_kind::auto_size || size.max.kind == breadth_kind::max_content)
					track.limit = std::max(track.limit, item.max_content);
				else if (size.max.kind == breadth_kind::min_content)
					track.limit = std::max(track.limit, item.min_content);
				track.limit = std::max(track.limit, track.base);
			}
		}
		for (auto& item : items)
		{
			const int start = item.area.column_start;
			const int end = std::min(item.area.column_end, columns);
			if (end - start <= 1 || item.min_content < 0) continue;
			int spanned = column_gap * (end - start - 1);
			for (int c = start; c < end; ++c) spanned += column_tracks[c].base;
			const int deficit = item.min_content - spanned;
			if (deficit <= 0) continue;
			std::vector<grid_track*> intrinsic;
			for (int c = start; c < end; ++c)
				if (column_tracks[c].is_intrinsic()) intrinsic.push_back(&column_tracks[c]);
			for (size_t k = 0; k < intrinsic.size(); ++k)
			{
				intrinsic[k]->base += deficit / static_cast<int>(intrinsic.size()) +
				                      (static_cast<int>(k) < deficit % static_cast<int>(intrinsic.size()) ? 1 : 0);
				intrinsic[k]->limit = std::max(intrinsic[k]->limit, intrinsic[k]->base);
			}
		}
		size_tracks(column_tracks, content_width, true, column_gap);

		// Rows: each item laid out once at the width of its columns; its height sizes the intrinsic rows it spans.
		init_tracks(row_tracks, height_definite ? definite_height : 0);
		for (auto& item : items)
		{
			const int width = std::max(0, span_extent(column_tracks, item.area.column_start,
			                                          std::min(item.area.column_end, columns)));
			// Measuring left the item laid out at the container's width; it need not be laid out at it again.
			if (!(item.max_content >= 0 && width == std::max(1, content_width))) item.el->render(0, 0, width);
			const int height = item.el->height();
			const int start = item.area.row_start;
			const int end = item.area.row_end;
			if (end - start == 1)
			{
				auto& track = row_tracks[start];
				if (track.is_intrinsic() || track.is_flexible())
				{
					track.base = std::max(track.base, height);
					track.limit = std::max(track.limit, track.base);
				}
			}
		}
		for (auto& item : items)
		{
			const int start = item.area.row_start;
			const int end = item.area.row_end;
			if (end - start <= 1) continue;
			int spanned = row_gap * (end - start - 1);
			for (int r = start; r < end; ++r) spanned += row_tracks[r].base;
			const int deficit = item.el->height() - spanned;
			if (deficit <= 0) continue;
			auto* target = &row_tracks[end - 1];
			for (int r = end - 1; r >= start; --r)
			{
				if (row_tracks[r].is_intrinsic() || row_tracks[r].is_flexible())
				{
					target = &row_tracks[r];
					break;
				}
			}
			target->base += deficit;
			target->limit = std::max(target->limit, target->base);
		}
		size_tracks(row_tracks, definite_height, height_definite, row_gap);

		// Each item, laid out at its columns' width above, moves to its area and stretches to the area's height
		// unless it has a height of its own. Its content is placed relative to it, so nothing is laid out again.
		for (auto& item : items)
		{
			auto* el = item.el;
			const int x = column_tracks[item.area.column_start].position;
			const int y = row_tracks[item.area.row_start].position;
			const int height = span_extent(row_tracks, item.area.row_start, item.area.row_end);

			el->m_pos.x += x;
			el->m_pos.y += y;

			const auto align = el->computed().align_self;
			const int room = height - el->height();
			if (align == flex_align_items_stretch && el->computed().height.is_predefined())
			{
				if (room > 0) el->m_pos.height += room;
			}
			else if (room > 0 && (align == flex_align_items_center || align == flex_align_items_flex_end))
			{
				el->m_pos.y += align == flex_align_items_center ? room / 2 : room;
			}
		}

		m_pos.height = row_tracks.empty() ? 0 : tracks_extent(row_tracks);
		return column_tracks.empty() ? 0 : tracks_extent(column_tracks);
	}
}
