/* pt_main.c - Entry point, console modes (--layout:, --render:, --test) and platform loop startup. */

#include "pt.h"

#include "libdesktop/platform/system.h"
#include "libdesktop/sys/heap.h"
#include "libdesktop/sys/resources.h"
#include "libdesktop/sys/time.h"

#include <stdio.h>
#include <string.h>

static dd_status app_start(void* ctx, const pf_start* start)
{
	pt_app_state* a = (pt_app_state*)ctx;

	ui_agent_command_line cmdline;
	ui_agent_command_line_parse(start->args, &cmdline);
	a->agent_mode = ui_agent_command_line_wanted(&cmdline);
	ui_agent_command_line_options(&cmdline, &a->agent_options);
	pt_parse_options(start->args, &a->options);
	a->unseen = a->options.eval_url.len != 0 ||
	            (a->agent_mode && a->agent_options.presence != (uint32_t)UI_AGENT_PRESENCE_VISIBLE);
	pt_load_appearance();

	/* Before anything can ask for a resource, and before the network's threads can hand one on. */
	(void)pt_host_start_decoder();
	if (!a->agent_mode || a->agent_options.allow.network)
	{
		(void)pt_host_open_network((dd_string)DD_STR("potato/1.0"));
	}

	if (a->options.eval_url.len != 0)
	{
		a->eval.active = true;
		a->eval.started_ns = sys_monotonic_ns();
		a->eval.last_activity_ns = a->eval.started_ns;
	}

	pf_window_desc desc;
	memset(&desc, 0, sizeof desc);
	desc.title = (dd_string)DD_STR("Potato");
	desc.size.width = 1200;
	desc.size.height = 800;
	desc.min_size.width = 480;
	desc.min_size.height = 240;
	desc.flags = (uint32_t)PF_WINDOW_ACCEPTS_DROPS;
	if ((pf_capabilities() & PF_CAP_DRAWN_CAPTION) != 0)
	{
		desc.flags |= (uint32_t)PF_WINDOW_DRAWN_CAPTION;
	}
	if (a->unseen)
	{
		desc.flags |= (uint32_t)PF_WINDOW_OFFSCREEN;
	}

	dd_status st = pf_window_open(PT_WINDOW_MAIN, &desc);
	if (st != DD_OK)
	{
		return st;
	}

	ui_window* w = pf_window_ui(PT_WINDOW_MAIN);
	st = pt_views_attach(w);
	if (st != DD_OK)
	{
		return st;
	}

	if (a->options.eval_url.len != 0)
	{
		char msg[1024];
		(void)snprintf(msg, sizeof msg, "Evaluation started: %.*s", (int)a->options.eval_url.len,
		               (const char*)a->options.eval_url.p);
		pt_eval_log(dd_string_cstr(msg));
		pt_navigate_typed(a->options.eval_url);
	}
	else if (a->options.startup_url.len != 0)
	{
		pt_navigate_typed(a->options.startup_url);
	}
	else
	{
		pt_navigate((dd_string)DD_STR("res://test.htm"), false);
	}
	pt_update_commands();
	return DD_OK;
}

static void app_stop(void* ctx)
{
	pt_app_state* a = (pt_app_state*)ctx;
	pt_set_full_screen(false);
	if (a->pending_http_id != 0 && a->http != NULL)
	{
		web_async_cancel(a->http, a->pending_http_id);
		a->pending_http_id = 0;
	}
	if (a->http != NULL)
	{
		web_async_stop(a->http);
	}
	pt_host_stop_network();
	pt_page_close(&a->page);
	pt_host_stop_decoder();
}

int main(int argc, char** argv)
{
	pt_app_init(sys_heap_allocator());
	pt_app_state* a = pt_app();

	dd_string args[128];
	const size_t n = (size_t)argc < 128 ? (size_t)argc : 128;
	for (size_t i = 0; i < n; ++i)
	{
		args[i] = dd_string_cstr(argv[i]);
	}
	pt_parse_options(dd_view_string_make(args, n), &a->options);

	if (a->options.console)
	{
		int rc = 0;
		if (a->options.capture.source.len != 0)
		{
			pt_capture_options cap = a->options.capture;
			if (a->options.width_given)
			{
				cap.width = a->options.layout_width;
			}
			cap.verbose = a->options.layout_verbose;
			rc = pt_run_capture(&cap);
		}
		else if (a->options.layout_path.len != 0)
		{
			rc = pt_run_layout(a->options.layout_path, a->options.layout_width, 896, a->options.layout_repeats,
			                   a->options.layout_verbose, a->options.layout_dump, a->options.layout_dump_json);
		}
		else
		{
			rc = pt_run_self_test(a->options.network_test);
		}
		pt_app_fini();
		return rc;
	}

	pf_config config;
	memset(&config, 0, sizeof config);
	if (!pt_unseen_run(argc, argv))
	{
		config.name = (dd_string)DD_STR("Potato");
	}
	config.alloc = a->alloc;
	config.render = PF_RENDER_SOFTWARE_DEFAULT;
	config.ui = pt_tables();
	config.agent = pt_agent_app();
	config.fonts.icon_font = sys_resource_bytes((dd_string)DD_STR("FluentSystemIcons-Resizable.ttf"));
	config.fonts.icons = (dd_string)DD_STR("FluentSystemIcons-Resizable");

	pf_app callbacks;
	memset(&callbacks, 0, sizeof callbacks);
	callbacks.ctx = a;
	callbacks.start = app_start;
	callbacks.stop = app_stop;

	const int code = pf_run(&config, &callbacks);
	pt_app_fini();
	return code;
}
