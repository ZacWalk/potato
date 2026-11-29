// capture.h - The headless render mode, --render: lays a page out at a chosen width and paints it with libdesktop's
// software renderer into a PNG file, with no window. A file is laid out as --layout: lays it out, offline and
// reproducibly; a web address is fetched with its stylesheets and images before it is painted.

#pragma once

class potato_host;

struct capture_options
{
	std::string source;
	std::string png_path;
	int width = 1280;
	// The height captured, and the viewport the page is laid out for; 0 captures the whole document.
	int height = 0;
	// When set, a copy scaled to this width is written beside the capture as <name>-preview.png.
	int preview_width = 0;
	bool verbose = false;
};

// Writes the PNG and prints what was captured. 0 on success; 11 when the source cannot be read or fetched, 12 when
// it lays out to nothing, 13 when the picture cannot be painted or written.
int run_capture(potato_host& host, const capture_options& options);

// The preview's path for a capture written to png_path: "page.png" becomes "page-preview.png".
std::string preview_path(std::string_view png_path);

// The packed BGRA surface as the bytes of an opaque PNG, through the platform's encoder: its fourth byte is dropped.
// Empty for an empty or unpacked surface, or where it cannot be encoded.
std::vector<uint8_t> encode_capture(const core::surface& picture);

// Writes the packed BGRA surface to a PNG file, as encode_capture encodes it, a relative path from the working
// directory. False when it cannot.
bool write_png_file(const std::string& path, const core::surface& picture);
