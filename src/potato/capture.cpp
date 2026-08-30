// capture.cpp - The headless render mode: fetches or reads a page, lets its stylesheets and images arrive through the
// UI queue, lays it out at the requested width and paints it into a software surface written out as PNG.

#include "pch.h"
#include "capture.h"
#include "webvis_host.h"
#include "document.h"
#include "style.h"

#include "libdesktop/render/software.h"

#include <condition_variable>

namespace
{
	// A software surface that tall is already over 150 MB at 1280 pixels wide.
	constexpr int max_capture_height = 32000;
	// --layout: lays a page out for this viewport height, so a capture of the whole page does too.
	constexpr int default_viewport_height = 896;

	bool is_web_url(const std::string_view url)
	{
		return (url.size() >= 7 && webvis::nicmp(url.data(), "http://", 7) == 0) ||
		       (url.size() >= 8 && webvis::nicmp(url.data(), "https://", 8) == 0);
	}

	core::file_path absolute_path(const std::string& path)
	{
		const bool drive_path = path.size() >= 3 && std::isalpha(static_cast<unsigned char>(path[0])) &&
		                        path[1] == ':' && core::is_path_sep(path[2]);
		const bool rooted_path = !path.empty() && core::is_path_sep(path[0]);
		if (drive_path || rooted_path) return core::file_path(path);

		auto base = std::string(platform::current_directory().text());
		if (!base.empty() && !core::is_path_sep(base.back())) base.push_back(core::preferred_path_sep);
		return core::file_path(base + path);
	}

	struct fetched_page
	{
		int status = 0;
		std::string content_type;
		std::string body;
		std::string error;
		// Where the server's redirects led.
		std::string url;
	};

	// The page itself, waited for on this thread: HTTP callbacks run on the session's workers.
	fetched_page fetch_page(const std::string& url)
	{
		fetched_page page;
		const auto session = platform::create_async_http_session("potato/1.0");
		if (!session)
		{
			page.error = "no HTTP session could be opened";
			return page;
		}

		std::mutex mutex;
		std::condition_variable done_signal;
		bool done = false;
		platform::async_http_callbacks callbacks;
		callbacks.on_url = [&](std::string url)
		{
			std::lock_guard lock(mutex);
			page.url = std::move(url);
		};
		callbacks.on_headers = [&](const int status, std::string content_type, uint64_t)
		{
			std::lock_guard lock(mutex);
			page.status = status;
			page.content_type = std::move(content_type);
		};
		callbacks.on_data = [&](const uint8_t* data, const size_t size)
		{
			std::lock_guard lock(mutex);
			page.body.append(reinterpret_cast<const char*>(data), size);
		};
		callbacks.on_complete = [&]
		{
			std::lock_guard lock(mutex);
			done = true;
			done_signal.notify_all();
		};
		callbacks.on_error = [&](std::string error)
		{
			std::lock_guard lock(mutex);
			page.error = std::move(error);
			done = true;
			done_signal.notify_all();
		};

		const auto request = session->get(url, callbacks);
		if (!request)
		{
			page.error = "the request could not be started";
			return page;
		}

		std::unique_lock lock(mutex);
		if (!done_signal.wait_for(lock, std::chrono::seconds(30), [&] { return done; }))
		{
			lock.unlock();
			request->cancel();
			page.error = "timed out after 30 seconds";
		}
		return page;
	}

	// Counts the resources a page asks for, so the capture can wait until the last of them has arrived.
	class capture_view final : public webvis::view_host
	{
	public:
		bool verbose = false;
		int pending = 0;
		int failed = 0;
		std::chrono::steady_clock::time_point last_activity = std::chrono::steady_clock::now();

		void layout() override { touch(); }
		void invalidate() override {}
		void open(const std::string&) override {}

		void diagnostic(const std::string& message) override
		{
			if (verbose) platform::write_stdout("  " + message + "\n");
		}

		void resource_started(const std::string& type, const std::string& url) override
		{
			++pending;
			touch();
			if (verbose) platform::write_stdout(std::format("  {} requested: {}\n", type, url));
		}

		void resource_finished(const std::string& type, const std::string& url, const bool ok) override
		{
			pending = std::max(0, pending - 1);
			if (!ok) ++failed;
			touch();
			if (verbose) platform::write_stdout(std::format("  {} {}: {}\n", type, ok ? "loaded" : "failed", url));
		}

	private:
		void touch() { last_activity = std::chrono::steady_clock::now(); }
	};

}

std::vector<uint8_t> encode_capture(const core::surface& picture)
{
	if (!core::is_packed(picture.format())) return {};
	// A page is drawn over white with no alpha, which a viewer would show as transparent: a capture keeps its colours
	// alone, as an opaque picture, which the encoder writes from a bgrx8 view of it.
	auto colours = picture.view();
	colours.format = core::pixel_format::bgrx8;
	return platform::encode_png(colours);
}

bool write_png_file(const std::string& path, const core::surface& picture)
{
	const auto bytes = encode_capture(picture);
	if (bytes.empty()) return false;
	const auto out = platform::open_file(absolute_path(path), platform::file_open_mode::create);
	if (!out) return false;
	out->write(bytes.data(), bytes.size());
	out->flush();
	return true;
}

std::string preview_path(const std::string_view png_path)
{
	const auto separator = png_path.find_last_of("/\\");
	const auto dot = png_path.find_last_of('.');
	const bool has_extension = dot != std::string_view::npos &&
	                           (separator == std::string_view::npos || dot > separator);
	const auto stem = has_extension ? png_path.substr(0, dot) : png_path;
	return std::string(stem) + "-preview.png";
}

int run_capture(potato_host& host, const capture_options& options)
{
	if (options.source.empty() || options.png_path.empty() || options.width < 1)
	{
		platform::write_stdout("Render: give --render:<file-or-url>, --png:<file> and a positive --width\n");
		return 11;
	}

	// A web page is fetched with everything it names; a file lays out as --layout: lays it out, offline, so the
	// capture is as reproducible as its dimensions.
	const bool web = is_web_url(options.source);
	std::string url = "https://example.invalid/";
	std::string bytes;
	std::string content_type = "text/html";
	if (web)
	{
		host.open_network("potato/1.0");
		auto page = fetch_page(options.source);
		if (!page.error.empty() || page.status >= 400 || page.body.empty())
		{
			platform::write_stdout(
				std::format("Render: cannot fetch {}: HTTP {} {}\n", options.source, page.status, page.error));
			return 11;
		}
		// The page's links and resources resolve against where it came from, which a redirect moves.
		url = page.url.empty() ? options.source : page.url;
		url = url.substr(0, url.find('#'));
		bytes = std::move(page.body);
		content_type = std::move(page.content_type);
	}
	else
	{
		const auto data = platform::blob_from_file(absolute_path(options.source));
		bytes.assign(reinterpret_cast<const char*>(data.data()), data.size());
		if (bytes.empty())
		{
			platform::write_stdout(std::format("Render: cannot read {}\n", options.source));
			return 11;
		}
	}

	capture_view view;
	view.verbose = options.verbose;
	const auto started = std::chrono::steady_clock::now();
	const auto doc = webvis::document::create_from_bytes(view, url, bytes, content_type);
	if (!doc) return 12;

	// Lay the page out once at the capture's size, so what it asks for depends on that width, as in a window.
	const int viewport_height = options.height > 0 ? options.height : default_viewport_height;
	const webvis::position viewport(0, 0, options.width, viewport_height);
	doc->client_pos(viewport);
	doc->render(options.width);

	// Stylesheets and images complete through the UI queue; offline, every request has already failed and the
	// queue only needs draining once.
	const auto quiet = web ? std::chrono::milliseconds(1500) : std::chrono::milliseconds(0);
	while (true)
	{
		platform::pump_ui_tasks(std::chrono::milliseconds(50));
		const auto now = std::chrono::steady_clock::now();
		if (view.pending == 0 && now - view.last_activity >= quiet) break;
		if (now - started >= std::chrono::seconds(60))
		{
			platform::write_stdout(std::format("Render: still waiting for {} resources after 60 s\n", view.pending));
			break;
		}
	}

	doc->client_pos(viewport);
	doc->render(options.width);
	if (doc->height() <= 0)
	{
		platform::write_stdout(std::format("Render: {} lays out to nothing\n", options.source));
		return 12;
	}

	const int height = options.height > 0 ? options.height : std::min(doc->height(), max_capture_height);
	const core::sizei extent{options.width, height};
	auto picture = std::make_shared<core::surface>();
	const auto context = render::create_surface_context(picture);
	if (!context) return 13;
	context->begin_draw(extent, render::default_font_size, {});
	context->clear(core::color(core::rgb(255, 255, 255)));
	{
		potato_device_context device(*context);
		const webvis::position clip(0, 0, options.width, height);
		webvis::renderer painter(device, viewport);
		doc->draw(painter, 0, 0, &clip);
	}
	if (context->render().failed || picture->empty() || !write_png_file(options.png_path, *picture))
	{
		platform::write_stdout(std::format("Render: cannot write {}\n", options.png_path));
		return 13;
	}

	platform::write_stdout(std::format("{}: {}x{}, captured {}x{} to {} ({} resources failed)\n", options.source,
	                                   doc->width(), doc->height(), extent.cx, extent.cy, options.png_path,
	                                   view.failed));
	std::vector<std::string> anomalies;
	const auto stats = doc->analyse_layout(&anomalies);
	if (stats.overflow_x || stats.negative_x || stats.zero_area_text || stats.unsized_image || stats.negative_size)
	{
		platform::write_stdout(std::format(
			"  anomalies: {} overflow-x, {} negative-x, {} zero-height-text, {} unsized-image, {} negative-size\n",
			stats.overflow_x, stats.negative_x, stats.zero_area_text, stats.unsized_image, stats.negative_size));
		if (options.verbose)
			for (const auto& a : anomalies) platform::write_stdout("    " + a + "\n");
	}

	if (options.preview_width > 0)
	{
		const core::sizei preview_extent{options.preview_width,
		                                 std::max(1, height * options.preview_width / options.width)};
		core::surface_ptr preview;
		const bool scaled = core::area_downscale(picture, preview, preview_extent) ||
		                    core::bilinear_resize(picture, preview, preview_extent);
		const auto path = preview_path(options.png_path);
		if (!scaled || !preview || !write_png_file(path, *preview))
		{
			platform::write_stdout(std::format("Render: cannot write {}\n", path));
			return 13;
		}
		platform::write_stdout(std::format("  preview {}x{} to {}\n", preview_extent.cx, preview_extent.cy, path));
	}
	return 0;
}
