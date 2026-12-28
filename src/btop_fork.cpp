// SPDX-License-Identifier: Apache-2.0

#include "btop_fork.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include <fmt/format.h>

#include "btop_config.hpp"
#include "btop_draw.hpp"
#include "btop_input.hpp"
#include "btop_theme.hpp"
#include "btop_tools.hpp"

using std::clamp;
using std::cmp_less;
using std::max;
using std::min;
using std::string;
using std::to_string;
using std::vector;

using namespace std::literals;
using namespace Tools;

namespace Fork {
	//* ---------------------------------------------- Layout ----------------------------------------------

	//? Below this width the cpu box can't be drawn correctly
	constexpr int cpu_min_width = 44;
	constexpr int mem_width_p = 40;
	constexpr int cpu_height_p = 32;
	//? Below this width there is no space for clock, battery and inline gpu info
	constexpr int title_min_width = 66;

	static int gpu_height() {
	#ifdef GPU_SUPPORT
		return Gpu::total_height;
	#else
		return 0;
	#endif
	}

	static int gpus_shown() {
	#ifdef GPU_SUPPORT
		return Gpu::shown;
	#else
		return 0;
	#endif
	}

	static bool wide_enough() {
		return Config::getB("mem_beside_cpu") and Term::width >= Mem::min_width + cpu_min_width;
	}

	bool mem_beside_cpu() {
		return wide_enough() and Cpu::shown and Mem::shown;
	}

	static int mem_width() {
		return clamp((int)round(Term::width * mem_width_p / 100.0), Mem::min_width, Term::width - cpu_min_width);
	}

	//* The middle strip: net and gpu boxes between cpu/mem and proc, one row if they fit next to each other
	struct strip_layout {
		int rows = 0; // 0 if the strip can't be used
		int row_height = 0;
		int gpus_per_row = 0;
		int cpu_height = 0;
		int height = 0;
		bool net_alone = false; // Net on a row of its own even though gpus are shown

		int y() const { return Config::getB("cpu_bottom") ? Term::height - cpu_height - height + 1 : cpu_height + 1; }
		//? The last row takes what is left if the height isn't evenly divisible
		int height_of(const int row) const { return row == rows - 1 ? height - row_height * row : row_height; }
	};

	constexpr int gpu_min_width = 36;
	constexpr int strip_min_height = 4;
	constexpr int strip_max_height = 6;

	//* Box in the strip, width is 0 if not used
	struct rect { int x = 0, y = 0, width = 0, height = 0; };
	static rect net_rect;
	static vector<rect> gpu_rects;

	//* Height needed in the cpu box for the inline gpu info
	static int inline_gpus([[maybe_unused]] const int gpus) {
	#ifdef GPU_SUPPORT
		const auto& show_gpu_info = Config::getS("show_gpu_info");
		if (gpu_info_fits()) return show_gpu_info == "On" ? Gpu::count : show_gpu_info == "Auto" ? Gpu::count - gpus : 0;
	#endif
		return 0;
	}

	static strip_layout get_strip(const bool net, const int gpus, const bool proc) {
		strip_layout strip;
		if (not clean_ui() or (not net and gpus == 0)) return strip;

		if (gpus > 0) {
			strip.net_alone = net and mem_width() / gpus < gpu_min_width;
			const int gpu_width = net and not strip.net_alone ? mem_width() : (int)Term::width;
			strip.gpus_per_row = clamp(gpu_width / gpu_min_width, 1, gpus);
		}
		const int rows = strip.net_alone + (gpus > 0 ? (int)ceil((double)gpus / strip.gpus_per_row) : 1);

		//? The original cpu box can't be drawn if the inline gpu info doesn't get its own lines
		const int inline_height = inline_gpus(gpus);
		const int cpu_min_height = Cpu::min_height + (clean_cpu() ? 0 : inline_height);

		if (proc) {
			strip.row_height = strip_max_height;
			if (Term::height < 36 or cpu_min_height + rows * strip_max_height + Proc::min_height > Term::height) strip.row_height = strip_min_height;
			strip.height = rows * strip.row_height;
			if (cpu_min_height + strip.height + Proc::min_height > Term::height) return strip;
			//? Same height as without the strip, unless that makes the proc box too small
			const int cpu_height = max(Cpu::min_height, (int)ceil(Term::height * cpu_height_p / 100.0)) + inline_height;
			strip.cpu_height = min(cpu_height, Term::height - strip.height - Proc::min_height);
		}
		else {
			if (cpu_min_height + rows * strip_min_height > Term::height) return strip;
			strip.cpu_height = clamp((int)round(Term::height * 0.55), cpu_min_height, Term::height - rows * strip_min_height);
			strip.height = Term::height - strip.cpu_height;
			strip.row_height = strip.height / rows;
		}
		strip.rows = rows;
		return strip;
	}

	static strip_layout get_strip() {
		return mem_beside_cpu() ? get_strip(Net::shown, gpus_shown(), Proc::shown) : strip_layout{};
	}

	int min_height(const string& boxes, const int height) {
		if (not (boxes.contains("cpu") and boxes.contains("mem") and wide_enough())) return height;
		int gpus = 0;
	#ifdef GPU_SUPPORT
		for (const auto& box : ssplit(boxes)) gpus += Gpu::count > 0 and box.starts_with("gpu");
	#endif
		return get_strip(boxes.contains("net"), gpus, boxes.contains("proc")).rows > 0 ? min(height, (int)Term::height) : height;
	}

	void place_cpu() {
		if (not mem_beside_cpu()) return;
		Mem::width = mem_width();
		Cpu::width = Term::width - Mem::width;

		if (const auto strip = get_strip(); strip.rows > 0) {
			Cpu::height = strip.cpu_height;
			Cpu::y = Config::getB("cpu_bottom") ? Term::height - Cpu::height + 1 : 1;
		}
		//? Nothing below except possibly gpu boxes, which at this point has their minimum height in Gpu::total_height
		else if (not Net::shown and not Proc::shown) {
			Cpu::height = max(Cpu::min_height, min(Term::height / (gpus_shown() + 1), Term::height - gpu_height()));
			if (Config::getB("cpu_bottom")) Cpu::y = Term::height - Cpu::height + 1;
		}
	}

#ifdef GPU_SUPPORT
	void place_gpus() {
		gpu_rects.clear();
		const auto strip = get_strip();
		if (strip.rows == 0) return;

		Gpu::total_height = strip.height;
		const bool beside_net = Net::shown and not strip.net_alone;
		const int area_x = beside_net ? Cpu::width + 1 : 1;
		const int area_width = Term::width - area_x + 1;

		for (int i = 0; i < Gpu::shown; i++) {
			const int row = i / strip.gpus_per_row;
			const int column = i % strip.gpus_per_row;
			//? The last row can have fewer boxes
			const int columns = min(strip.gpus_per_row, Gpu::shown - row * strip.gpus_per_row);
			const int strip_row = row + strip.net_alone;
			const int left = area_width * column / columns;
			const rect r {
				.x = area_x + left,
				.y = strip.y() + strip_row * strip.row_height,
				.width = area_width * (column + 1) / columns - left,
				.height = strip.height_of(strip_row)
			};
			gpu_rects.push_back(r);

			const int panel = Gpu::shown_panels.at(i);
			Gpu::x_vec.at(i) = r.x;
			Gpu::y_vec.at(i) = r.y;
			Gpu::box.at(i) = Draw::createBox(r.x, r.y, r.width, r.height, Theme::c("cpu_box"), true, "gpu" + to_string(panel), "", (panel + 5) % 10);

			string name = Config::getS("custom_gpu_name" + to_string(panel));
			if (name.empty()) name = Gpu::gpu_names.at(panel);
			if (name = uresize(name, max(0, r.width - 13)); not name.empty())
				Gpu::box.at(i) += Mv::to(r.y, r.x + 9) + Theme::c("cpu_box") + Symbols::title_left + Theme::c("title") + Fx::b + name
					+ Fx::ub + Theme::c("cpu_box") + Symbols::title_right;
		}
	}
#endif

	void place_mem() {
		if (not mem_beside_cpu()) return;
		Mem::x = Cpu::width + 1;
		Mem::y = Cpu::y;
		Mem::width = Term::width - Cpu::width;
		Mem::height = Cpu::height;
	}

	void place_net() {
		net_rect = {};
		if (not mem_beside_cpu()) return;
		if (const auto strip = get_strip(); strip.rows > 0) {
			Net::x = 1;
			Net::y = strip.y();
			Net::width = gpus_shown() > 0 and not strip.net_alone ? Cpu::width : (int)Term::width;
			Net::height = strip.height_of(0);
			net_rect = { Net::x, Net::y, Net::width, Net::height };
			return;
		}
		Net::height = Term::height - Cpu::height - gpu_height();
		Net::y = (Config::getB("cpu_bottom") ? 1 : Cpu::height + 1) + gpu_height();
	}

	void place_proc() {
		if (not mem_beside_cpu()) return;
		if (const auto strip = get_strip(); strip.rows > 0) {
			Proc::x = 1;
			Proc::y = Config::getB("cpu_bottom") ? 1 : Cpu::height + strip.height + 1;
			Proc::width = Term::width;
			Proc::height = Term::height - Cpu::height - strip.height;
			return;
		}
		Proc::width = Term::width - (Net::shown ? Net::width : 0);
		Proc::x = Config::getB("proc_left") ? 1 : Term::width - Proc::width + 1;
	}

	bool clean_net() {
		return net_rect.width > 0;
	}

	bool clean_gpu(const unsigned long index) {
		return index < gpu_rects.size();
	}

	static bool has_battery() {
		return Config::getB("show_battery") and Cpu::has_battery;
	}

	bool clock_fits() {
		if (clean_cpu()) return false;
		if (not mem_beside_cpu()) return true;
		//? The battery meter is only shown from a width of 100
		const int needed = not has_battery() ? title_min_width : Cpu::width >= 100 ? 106 : 84;
		return Cpu::width >= needed;
	}

	bool battery_fits() {
		return not mem_beside_cpu() or Cpu::width >= title_min_width;
	}

	bool gpu_info_fits() {
		return clean_cpu() or not mem_beside_cpu() or Term::width - mem_width() >= title_min_width;
	}

	//* ---------------------------------------------- Clean UI --------------------------------------------

	bool clean_ui() {
		return Config::getB("clean_ui");
	}

	bool clean_cpu() {
		return clean_ui() and not Config::getB("cpu_show_graph");
	}

	bool show_button(const string& key, const bool active) {
		if (not clean_ui() or active) return true;
		Input::mouse_mappings.erase(key);
		return false;
	}

	string cpu_box() {
		using namespace Cpu;
		return Draw::createBox(x, y, width, height, Theme::c("cpu_box"), true, "cpu", "", 1);
	}

	static double gb_size() {
		return Config::getB("base_10_sizes") ? 1e9 : (double)(1 << 30);
	}

	static double mb_size() {
		return Config::getB("base_10_sizes") ? 1e6 : (double)(1 << 20);
	}

	//* "1.23 GB", "45 MB" or a dash if less than 1 MB
	static string size_string(const uint64_t bytes) {
		if (bytes >= gb_size()) return fmt::format("{:.2f} GB", bytes / gb_size());
		if (bytes >= mb_size()) return fmt::format("{:.0f} MB", bytes / mb_size());
		return "–";
	}

	static const string& percent_color(const string& gradient, const long long value) {
		return Theme::g(gradient).at(clamp(value, 0ll, 100ll));
	}

	static string graph_symbol(const string& box) {
		return Config::getB("tty_mode") ? "tty" : Config::getS("graph_symbol_" + box);
	}

	//* Dotted background of the original graphs, index 6 of Symbols::graph_symbols which is local to btop_draw.cpp
	static string graph_background(const string& symbol) {
		const auto& symbol_set = symbol == "default" ? Config::getS("graph_symbol") : symbol;
		return symbol_set == "tty" ? "░" : symbol_set == "block" ? "▄" : "⣀";
	}

	//* Battery info in order of decreasing size, empty strings if there is no battery
	static std::array<string, 3> battery_strings() {
		if (not has_battery()) return {};
		const auto& [percent, watts, seconds, status] = Cpu::current_bat;
		const string base = fmt::format("{}{}%", status == "charging" ? "▲" : "", percent);
		string time, time_text;
		if (seconds > 0 and is_in(status, "charging", "discharging")) {
			const long minutes = seconds / 60;
			time = " · " + (minutes >= 60 ? fmt::format("{}h{:02}", minutes / 60, minutes % 60) : fmt::format("{}min", minutes));
			time_text = status == "charging" ? " until full" : " left";
		}
		const string power = watts >= 0.05f and Config::getB("show_battery_watts") ? fmt::format(" · {:.1f}W", watts) : "";
		return { base + time + time_text + power, base + time, base };
	}

	//* Everything on the top line of the cpu box after the box title
	static string cpu_title() {
		using namespace Cpu;
		const auto& custom = Config::getS("custom_cpu_name");
		const string& name = custom.empty() ? cpuName : custom;
		const string name_hz = name + (Config::getB("show_cpu_freq") and not cpuHz.empty() ? " · " + cpuHz : "");
		const auto battery = battery_strings();

		//? Use the first combination that fits. Every non empty string needs 2 characters for the brackets and 1 for spacing
		const int space = width - 10;
		const auto size = [](const string& str) { return str.empty() ? 0 : (int)ulen(str) + 3; };
		string left, right;
		for (const auto& [l, r] : {
			std::pair(name_hz, battery[0]), std::pair(name_hz, battery[1]), std::pair(name_hz, battery[2]),
			std::pair(name, battery[2]), std::pair(string(), battery[2])
		}) {
			left = l;
			right = r;
			if (size(left) + size(right) <= space) break;
		}

		const string line_color = Theme::c("cpu_box");
		const auto item = [&](const string& str) {
			return str.empty() ? "" : line_color + Symbols::h_line + Symbols::title_left + Theme::c("title") + Fx::b + str
				+ Fx::ub + line_color + Symbols::title_right;
		};
		return Mv::to(y, x + 8) + item(left) + line_color
			+ Symbols::h_line * max(0, space - size(left) - size(right))
			+ item(right);
	}

#ifdef GPU_SUPPORT
	//* "1.2 / 8.0 GB"
	static string vram_string(const Gpu::gpu_info& gpu) {
		const bool use_gb = gpu.mem_total >= gb_size();
		const double unit = use_gb ? gb_size() : mb_size();
		return fmt::format("{:.{}f} / {:.{}f} {}", gpu.mem_used / unit, use_gb ? 1 : 0, gpu.mem_total / unit, use_gb ? 1 : 0, use_gb ? "GB" : "MB");
	}
#endif

	string draw_cpu(
		const Cpu::cpu_info& cpu,
	#ifdef GPU_SUPPORT
		const vector<Gpu::gpu_info>& gpus,
	#endif
		const bool data_same
	) {
		using namespace Cpu;
		static Draw::Meter meter;
		static vector<Draw::Graph> graphs;

		if (cpu.cpu_percent.at("total").empty() or cpu.core_percent.empty() or cpu.core_percent.front().empty()) return "";

		const string main_fg = Theme::c("main_fg");
		const string dim = Theme::c("inactive_fg");
		const auto& temp_scale = Config::getS("temp_scale");
		const bool show_temps = Config::getB("check_temp") and got_sensors and not cpu.temp.empty() and not cpu.temp.front().empty();
		const bool core_temps = show_temps and not cpu_temp_only and Config::getB("show_coretemp");
		const bool show_watts = Config::getB("show_cpu_watts") and supports_watts;
		const int inner_width = width - 4;

		//* Total usage, one line each for cpu and gpus
		struct usage_line {
			string label;
			long long percent;
			string temp, extra;
		};
		vector<usage_line> lines;

		const auto temp_string = [&](const long long temp, const long long temp_max) {
			const auto [value, unit] = celsius_to(temp, temp_scale);
			return percent_color("temp", temp * 100 / (temp_max <= 0 ? 90 : temp_max)) + rjust(fmt::format("{}{}", value, unit), 7, true) + main_fg;
		};

		lines.push_back({
			"CPU", cpu.cpu_percent.at("total").back(),
			show_temps ? temp_string(cpu.temp.front().back(), cpu.temp_max) : "",
			show_watts ? fmt::format("{:.1f} W", cpu.usage_watts) : ""
		});

	#ifdef GPU_SUPPORT
		const auto& show_gpu_info = Config::getS("show_gpu_info");
		for (size_t i = 0; i < gpus.size() and show_gpu_info != "Off"; i++) {
			if (show_gpu_info == "Auto" and v_contains(Gpu::shown_panels, (int)i)) continue;
			const auto& gpu = gpus.at(i);
			const auto& supported = gpu.supported_functions;
			usage_line line { .label = gpus.size() > 1 ? fmt::format("GP{}", i) : "GPU", .percent = 0, .temp = "", .extra = "" };
			if (const auto& percent = gpu.gpu_percent.at("gpu-totals"); supported.gpu_utilization and not percent.empty())
				line.percent = percent.back();
			if (supported.temp_info and Config::getB("check_temp") and not gpu.temp.empty())
				line.temp = temp_string(gpu.temp.back(), gpu.temp_max);
			if (supported.mem_used and supported.mem_total) {
				line.extra = vram_string(gpu);
			}
			if (supported.pwr_usage) line.extra += (line.extra.empty() ? "" : " · ") + fmt::format("{:.0f} W", gpu.pwr_usage / 1000.0);
			lines.push_back(std::move(line));
		}
	#endif

		const bool any_temp = std::ranges::any_of(lines, [](const auto& l) { return not l.temp.empty(); });
		const bool any_extra = inner_width >= 70 and std::ranges::any_of(lines, [](const auto& l) { return not l.extra.empty(); });
		constexpr int extra_width = 24;
		const int meter_width = inner_width - 4 - 5 - 7 * any_temp - extra_width * any_extra;

		//* Columns for the cores: label, graph, percent and temperature
		constexpr int gap = 1; // Separator
		const int text_width = 8 + 6 * core_temps;
		const int core_count = Shared::coreCount;
		const auto columns_for = [&](const int rows) { return (int)ceil((double)core_count / max(1, rows)); };
		const auto cell_width_for = [&](const int cols) { return (inner_width - gap * (cols - 1)) / cols; };

		//? Keep an empty line above the cores if there is space for it
		const int free_rows = max(1, height - 2 - (int)lines.size());
		const bool spacing = free_rows > 1 and cell_width_for(columns_for(free_rows - 1)) >= text_width + 3;
		const int rows = free_rows - spacing;
		const int cols = clamp(columns_for(rows), 1, max(1, (inner_width + gap) / (text_width + gap)));
		const int used_rows = min(rows, columns_for(cols));
		const int cell_width = cell_width_for(cols);
		const int graph_width = cell_width - text_width >= 3 ? cell_width - text_width - 1 : 0;

		const string symbol = graph_symbol("cpu");
		const string graph_bg = graph_background(symbol);

		string out;
		out.reserve(width * height);

		const bool redrawn = redraw;
		static int last_meter_width{};
		if (redraw or last_meter_width != meter_width or cmp_less(graphs.size(), graph_width > 0 ? core_count : 0)) {
			last_meter_width = meter_width;
			out += box;
			meter = Draw::Meter{max(1, meter_width), "cpu"};
			graphs.clear();
			if (graph_width > 0) {
				for (const auto& data : cpu.core_percent) graphs.emplace_back(graph_width, 1, "cpu", data, symbol);
			}
		}

		out += Fx::ub + cpu_title();

		int line_y = y + 1;
		for (const auto& line : lines) {
			out += Mv::to(line_y++, x + 2) + main_fg + Fx::b + ljust(line.label, 4) + Fx::ub + meter(line.percent)
				+ percent_color("cpu", line.percent) + rjust(to_string(line.percent) + '%', 5) + main_fg;
			if (any_temp) out += line.temp.empty() ? string(7, ' ') : line.temp;
			if (any_extra) out += dim + rjust(line.extra, extra_width, true);
		}
		line_y += spacing;

		for (int n = 0; n < min(core_count, used_rows * cols) and cmp_less(n, cpu.core_percent.size()); n++) {
			const auto& data = cpu.core_percent.at(n);
			if (data.empty()) continue;
			const bool enabled = not cpu.active_cpus.has_value() or v_contains(cpu.active_cpus.value(), n);
			out += Mv::to(line_y + n % used_rows, x + 2 + (n / used_rows) * (cell_width + gap))
				+ (enabled ? main_fg : dim) + (core_count > 100 ? ljust(to_string(n), 4) : Fx::b + 'C' + Fx::ub + ljust(to_string(n), 3));
			if (graph_width > 0) out += dim + graph_bg * graph_width + Mv::l(graph_width) + graphs.at(n)(data, data_same or redrawn) + ' ';
			out += (enabled ? percent_color("cpu", data.back()) : dim) + rjust(to_string(data.back()) + '%', 4);
			if (core_temps) {
				if (cmp_less(n + 1, cpu.temp.size()) and not cpu.temp.at(n + 1).empty()) {
					const auto temp = cpu.temp.at(n + 1).back();
					const auto [value, unit] = celsius_to(temp, temp_scale);
					out += percent_color("temp", temp * 100 / (cpu.temp_max <= 0 ? 90 : cpu.temp_max)) + rjust(fmt::format("{}{}", value, unit), 6, true);
				}
				else out += string(6, ' ');
			}
			if (n / used_rows < cols - 1) out += Theme::c("div_line") + Symbols::v_line;
		}

		if (Config::getB("show_uptime")) {
			string uptime = sec_to_dhms(system_uptime());
			if (uptime.size() > 8) uptime.resize(uptime.size() - 3);
			if (container_engine.has_value()) uptime += " · " + container_engine.value();
			out += Mv::to(y + height - 1, x + 2) + dim + " up " + uptime + ' ' + Theme::c("cpu_box") + Symbols::h_line * 2;
		}

		redraw = false;
		return out + Fx::reset;
	}

	void drop_loopback(vector<string>& interfaces) {
		//? "lo" on Linux, "lo0" on macOS and the BSDs
		const auto is_loopback = [](const string& iface) {
			return iface.starts_with("lo") and iface.find_first_not_of("0123456789", 2) == string::npos;
		};
		if (not std::ranges::all_of(interfaces, is_loopback)) std::erase_if(interfaces, is_loopback);
	}

	string draw_net(const Net::net_info& net, const bool data_same) {
		using namespace Net;
		static std::unordered_map<string, Draw::Graph> graphs;
		static string old_ip;

		const string& ip = net.ipv4.empty() ? net.ipv6 : net.ipv4;
		if (old_ip != ip) {
			old_ip = ip;
			redraw = true;
		}

		const string line_color = Theme::c("net_box");
		const string main_fg = Theme::c("main_fg");
		const string dim = Theme::c("inactive_fg");
		const string symbol = graph_symbol("net");
		const string graph_bg = graph_background(symbol);

		string out;
		out.reserve(width * height);

		if (redraw) {
			//? Interface selector to the right and address to the left if there is space for it
			const string iface = uresize(selected_iface, 15);
			const int iface_size = ulen(iface);
			const int iface_x = x + width - iface_size - 9;
			out += Draw::createBox(x, y, width, height, line_color, true, "net", "", 3)
				+ Mv::to(y, iface_x) + line_color + Symbols::title_left + Fx::b + Theme::c("hi_fg") + Symbols::left + "b "
				+ Theme::c("title") + iface + Theme::c("hi_fg") + " n" + Symbols::right + Fx::ub + line_color + Symbols::title_right;
			Input::mouse_mappings["b"] = {y, iface_x + 1, 1, 3};
			Input::mouse_mappings["n"] = {y, iface_x + 4 + iface_size, 1, 3};
			if (not ip.empty() and cmp_less(ip.size() + 2, iface_x - x - 9))
				out += Mv::to(y, x + 8) + line_color + Symbols::title_left + Theme::c("title") + Fx::b + ip + Fx::ub + line_color + Symbols::title_right;
		}

		const int inner_width = width - 4;
		const bool label = inner_width >= 50;
		const int total_width = label ? 17 : 11;
		constexpr int speed_width = 14;
		const int graph_width = max(1, inner_width - speed_width - total_width);
		const bool upload_first = Config::getB("swap_upload_download");

		int line_y = y + 1;
		for (const bool first : {true, false}) {
			const string dir = first == upload_first ? "upload" : "download";
			const auto& data = net.bandwidth.at(dir);
			const auto& stat = net.stat.at(dir);
			const int graph_height = (height - 2 + first) / 2;

			if (data.empty()) graphs.erase(dir);
			else if (redraw or not graphs.contains(dir)) {
				const long long max_value = Config::getB("net_auto") ? graph_max[dir] : ((long long)Config::getI("net_" + dir) << 20) / 8;
				graphs[dir] = Draw::Graph{graph_width, graph_height, dir, data, symbol, false, true, max_value};
			}

			out += Mv::to(line_y, x + 2) + Fx::ub + main_fg + (dir == "upload" ? "▲ " : "▼ ")
				+ ljust(floating_humanizer(stat.speed, false, 0, false, true), speed_width - 2);
			if (graphs.contains(dir)) out += graphs.at(dir)(data, data_same or redraw or not net.connected);
			else out += dim + graph_bg * graph_width;
			out += Mv::to(line_y, x + 2 + speed_width + graph_width) + dim + (label ? "  total" : " ")
				+ main_fg + rjust(floating_humanizer(stat.total), 10);
			line_y += graph_height;
		}

		redraw = false;
		return out + Fx::reset;
	}

#ifdef GPU_SUPPORT
	string draw_gpu(const Gpu::gpu_info& gpu, const unsigned long index, const bool force_redraw, const bool data_same) {
		static std::unordered_map<unsigned long, Draw::Graph> graphs;

		const auto& [x, y, width, height] = gpu_rects.at(index);
		const auto& supported = gpu.supported_functions;
		const int inner_width = width - 4;
		const int inner_height = height - 2;
		//? Temperature and power on the first line if there isn't space for lines of their own
		const bool compact = inner_height < 4;

		const auto last_percent = [&](const string& name) {
			const auto& data = gpu.gpu_percent.at(name);
			return data.empty() ? 0ll : clamp(data.back(), 0ll, 100ll);
		};

		struct meter_line {
			string label, gradient;
			long long percent;
			string value;
		};
		vector<meter_line> lines;

		const auto usage = last_percent("gpu-totals");
		string temp, power;
		if (supported.temp_info and Config::getB("check_temp") and not gpu.temp.empty()) {
			const auto [value, unit] = celsius_to(gpu.temp.back(), Config::getS("temp_scale"));
			temp = fmt::format("{}{}", value, unit);
		}
		if (supported.pwr_usage) power = fmt::format("{:.0f} W", gpu.pwr_usage / 1000.0);

		string usage_value = supported.gpu_utilization ? to_string(usage) + '%' : "–";
		if (compact) {
			for (const auto& str : {temp, power}) {
				if (not str.empty()) usage_value += " · " + str;
			}
		}
		lines.push_back({"GPU", "cpu", usage, usage_value});
		if (supported.mem_used and supported.mem_total and gpu.mem_total > 0)
			lines.push_back({"VRAM", "used", last_percent("gpu-vram-totals"), vram_string(gpu)});
		if (not compact) {
			if (not temp.empty())
				lines.push_back({"TEMP", "temp", clamp(gpu.temp.back() * 100 / max(1ll, gpu.temp_max), 0ll, 100ll), temp});
			if (not power.empty())
				lines.push_back({"PWR", "cached", last_percent("gpu-pwr-totals"), power});
		}

		const int value_width = compact ? 21 : 15;
		const int meter_width = max(1, inner_width - 5 - value_width);
		const int graph_height = supported.gpu_utilization ? inner_height - (int)lines.size() : 0;
		const string symbol = graph_symbol("gpu");

		string out;
		if (force_redraw) Gpu::redraw.at(index) = true;
		const bool redrawn = Gpu::redraw.at(index);
		if (redrawn) {
			out += Gpu::box.at(index);
			graphs.erase(index);
		}

		int line_y = y + 1;
		for (const auto& [label, gradient, percent, value] : lines) {
			out += Mv::to(line_y++, x + 2) + Theme::c("main_fg") + Fx::b + ljust(label, 5) + Fx::ub
				+ Draw::Meter{meter_width, gradient}(percent)
				+ percent_color(gradient, percent) + rjust(value, value_width, true);
		}

		//? Usage history in what is left of the box
		const auto& data = gpu.gpu_percent.at("gpu-totals");
		if (graph_height > 0 and not data.empty()) {
			if (not graphs.contains(index)) graphs[index] = Draw::Graph{inner_width, graph_height, "cpu", data, symbol, false, true};
			out += Mv::to(line_y, x + 2) + graphs.at(index)(data, data_same or redrawn);
		}

		Gpu::redraw.at(index) = false;
		return out + Fx::reset;
	}
#endif

	//* --------------------------------------------- Processes ---------------------------------------------

	bool grouped_view() {
		return Config::getB("proc_grouped");
	}

	bool tree_view() {
		return Config::getB("proc_tree") and not grouped_view();
	}

	bool toggle_view(const std::string_view key) {
		if (key == "v")
			Config::flip("proc_grouped");
		else if (key == "e" and grouped_view()) {
			Config::set("proc_grouped", false);
			Config::set("proc_tree", true);
		}
		else
			return false;
		return true;
	}

	const vector<string>& sort_options() {
		static const vector<string> grouped { "name", "memory", "cpu direct", "cpu lazy" };
		return grouped_view() ? grouped : Proc::sort_vector;
	}

	const string& sorting() {
		static const string fallback = "cpu lazy";
		const auto& current = Config::getS("proc_sorting");
		return v_contains(sort_options(), current) ? current : fallback;
	}

	//* ------------------------------------------- Application names ----------------------------------------

	static string basename(const string& path) {
		return path.substr(path.rfind('/') + 1);
	}

	//* Lowercase with dashes instead of spaces
	static string to_key(const string& str) {
		return s_replace(str_to_lower(str), " ", "-");
	}

	//* Names of graphical applications from .desktop files, by name of binary, window class and application name
	static const std::unordered_map<string, string>& desktop_names() {
		static const auto names = [] {
			std::unordered_map<string, string> by_binary, by_other;
			std::unordered_map<string, int> binary_args;

			vector<string> dirs;
			const auto env = [](const char* name) { const char* value = std::getenv(name); return string(value == nullptr ? "" : value); };
			dirs.push_back(env("XDG_DATA_HOME").empty() ? env("HOME") + "/.local/share" : env("XDG_DATA_HOME"));
			const string data_dirs = env("XDG_DATA_DIRS");
			for (const auto& dir : ssplit(data_dirs.empty() ? "/usr/local/share:/usr/share" : data_dirs, ':')) dirs.emplace_back(dir);
			dirs.push_back("/var/lib/flatpak/exports/share");

			for (const auto& dir : dirs) {
				std::error_code error;
				for (const auto& file : std::filesystem::directory_iterator(dir + "/applications", error)) {
					if (file.path().extension() != ".desktop") continue;
					std::ifstream stream(file.path());
					string name, exec, window_class;
					bool in_entry = false, ignored = false;
					for (string line; std::getline(stream, line);) {
						if (line.starts_with('[')) in_entry = line == "[Desktop Entry]";
						else if (not in_entry) continue;
						else if (line.starts_with("Name=")) name = line.substr(5);
						else if (line.starts_with("Exec=")) exec = line.substr(5);
						else if (line.starts_with("StartupWMClass=")) window_class = line.substr(15);
						//? Command line programs are better known by the name of the command
						else if (line == "NoDisplay=true" or line == "Hidden=true" or line == "Terminal=true") ignored = true;
					}
					if (ignored or name.empty()) continue;

					int args = -1;
					bool is_launcher = false;
					string binary;
					for (const auto& arg : ssplit(exec)) {
						const string value { arg };
						if (++args == 0) binary = basename(s_replace(value, "\"", ""));
						else if (value.starts_with('%') or value == "--") args--;
						//? Something else is started by the binary, for example "launcher open app"
						else if (not value.starts_with('-')) is_launcher = true;
					}
					if (is_launcher) continue;
					if (not binary.empty()) {
						const auto known = binary_args.find(binary);
						if (known == binary_args.end() or args < known->second) {
							binary_args[binary] = args;
							by_binary[binary] = name;
						}
					}
					if (not window_class.empty()) by_other.try_emplace(to_key(window_class), name);
					by_other.try_emplace(to_key(name), name);
				}
			}
			by_binary.merge(by_other);
			return by_binary;
		}();
		return names;
	}

	static string find_desktop_name(const string& key) {
		const auto& names = desktop_names();
		if (const auto it = names.find(key); it != names.end()) return it->second;
		if (const auto it = names.find(to_key(key)); it != names.end()) return it->second;
		return "";
	}

	//* Find the name from the install directory in <path>, like "/usr/lib/<app>/..." or "/opt/<app>/..."
	static string name_from_directory(const string& path) {
		for (const string prefix : {"/usr/lib/", "/usr/share/", "/opt/"}) {
			if (not path.starts_with(prefix)) continue;
			const auto end = path.find('/', prefix.size());
			if (end == string::npos) return "";
			auto dir = path.substr(prefix.size(), end - prefix.size());
			if (dir.ends_with("-bin")) dir.resize(dir.size() - 4);
			return find_desktop_name(dir);
		}
		return "";
	}

	using pid_map = std::unordered_map<size_t, const Proc::proc_info*>;

	static string find_app_name(const Proc::proc_info& proc, const pid_map& pids) {
		//? Applications without a usable .desktop file
		if (proc.name.starts_with("qemu-system")) return "QEMU";
		if (proc.name == "claude") return "Claude Code";

	#ifdef __APPLE__
		//? Use the outermost bundle, helpers are located inside of the main application
		if (const auto end = proc.cmd.find(".app/Contents/"); proc.cmd.starts_with('/') and end != string::npos)
			return basename(proc.cmd.substr(0, end));
		return proc.name;
	#else
		//? The main process of an electron app has the path to the app as an argument, the others are found through their parent
		const auto* p = &proc;
		if (p->name.starts_with("electron")) {
			for (int depth = 0; depth < 8 and p->cmd.contains(" --type="); depth++) {
				const auto parent = pids.find(p->ppid);
				if (parent == pids.end() or not parent->second->name.starts_with("electron")) break;
				p = parent->second;
			}
			for (const auto& arg : ssplit(p->cmd)) {
				const string value { arg };
				const string name = value.starts_with("--class=") ? find_desktop_name(value.substr(8)) : name_from_directory(value);
				if (not name.empty()) return name;
			}
			return proc.name;
		}

		const string path = proc.cmd.substr(0, proc.cmd.find(' '));
		const string binary = basename(path);
		//? Firefox based browsers rename their child processes to "Isolated Web Co", "WebExtensions" etc
		const bool is_binary = proc.cmd.contains(" -contentproc") or (not proc.name.empty() and binary.starts_with(proc.name));
		if (const auto name = find_desktop_name(is_binary ? binary : proc.name); not name.empty()) return name;
		if (const auto name = name_from_directory(path); not name.empty()) return name;
		return is_binary and proc.cmd.contains(" -contentproc") ? binary : proc.name;
	#endif
	}

	//* Cached version of find_app_name()
	static const string& app_name(const Proc::proc_info& p, const pid_map& pids) {
		struct entry {
			uint64_t started;
			string original, name;
		};
		static std::unordered_map<size_t, entry> cache;
		if (cache.size() > 2 * pids.size() + 1000) cache.clear();

		auto& cached = cache[p.pid];
		if (cached.name.empty() or cached.started != p.cpu_s or cached.original != p.name)
			cached = { p.cpu_s, p.name, find_app_name(p, pids) };
		return cached.name;
	}

	static bool is_kernel_thread([[maybe_unused]] const Proc::proc_info& p) {
	#ifdef __linux__
		return p.pid == 2 or p.ppid == 2;
	#else
		return false;
	#endif
	}

	//? Not a valid pid on any platform, so nothing can happen to a real process if it would be used as one
	constexpr int other_pid = std::numeric_limits<int>::max();

	//* Row with the cpu usage missing in <groups>: kernel threads and processes that exited since the last update
	static void add_other(vector<Proc::proc_info>& groups) {
		//? The total isn't updated without the cpu box
		if (not Cpu::shown) return;
		const auto& total = Cpu::collect(true).cpu_percent.at("total");
		if (total.empty()) return;

		const double cores = max(1l, (long)Shared::coreCount);
		const double scale = Config::getB("proc_per_core") ? cores : 1.0;
		double listed = 0;
		for (const auto& p : groups) listed += p.cpu_p / scale;
		//? The total is a whole number, ignore differences that can be caused by rounding
		double missing = total.back() - listed;
		if (missing < 1.0) missing = 0.0;

		Proc::proc_info other;
		other.pid = other_pid;
		other.name = "Other";
		other.cpu_p = missing * scale;
		other.cpu_c = missing * cores / 100.0;
		groups.push_back(std::move(other));
	}

	bool blocked_by_other(const std::string_view key) {
		if (not grouped_view() or not is_in(key, "enter", "info_enter", "F", "t", "s", "N", Config::getB("vim_keys") ? "K" : "k")) return false;
		//? The selected pid is set while drawing, make sure it's the current one if the selection was just moved
		atomic_wait(Runner::active);
		Config::unlock();
		return Config::getI("proc_selected") > 0 and Config::getI("selected_pid") == other_pid;
	}

	void group_processes(vector<Proc::proc_info>& plist) {
		if (not grouped_view()) return;

		static vector<string> last_order;
		static string last_sorting;
		static bool last_reversed{};

		vector<Proc::proc_info> groups;
		std::unordered_map<string, size_t> index;

		pid_map pids;
		for (const auto& p : plist) pids.emplace(p.pid, &p);
		vector<string> names;
		names.reserve(plist.size());
		for (const auto& p : plist) names.push_back(app_name(p, pids));

		//? Show the whole group if the filter matches any process in it or the name of the group
		const auto& filter = Config::getS("proc_filter");
		std::unordered_set<string> matches;
		for (size_t i = 0; i < plist.size(); i++) {
			if (not plist.at(i).filtered or (not filter.starts_with('!') and s_contains_ic(names.at(i), filter))) matches.insert(names.at(i));
		}

		for (size_t i = 0; i < plist.size(); i++) {
			auto& p = plist.at(i);
			auto& name = names.at(i);
			//? Processes that exited while being read have no name
			if (is_kernel_thread(p) or name.empty() or not matches.contains(name)) continue;
			p.filtered = false;
			const auto [it, is_new] = index.try_emplace(name, groups.size());
			if (is_new) {
				groups.push_back(std::move(p));
				groups.back().name = std::move(name);
				continue;
			}

			auto& group = groups.at(it->second);
			const auto cpu_p = group.cpu_p + p.cpu_p;
			const auto cpu_c = group.cpu_c + p.cpu_c;
			const auto mem = group.mem + p.mem;
			const auto threads = group.threads + p.threads;

			//? The oldest living process represents the group, it's the target for signals, details and following
			const auto age = [](const Proc::proc_info& i) { return std::tuple(i.state == 'X', i.cpu_s, i.pid); };
			if (age(p) < age(group)) {
				group = std::move(p);
				group.name = std::move(name);
			}
			group.cpu_p = cpu_p;
			group.cpu_c = cpu_c;
			group.mem = mem;
			group.threads = threads;
		}

		if (filter.empty()) add_other(groups);

		const auto& sorting = Fork::sorting();
		const auto reversed = Config::getB("proc_reversed");

		if (Config::getB("pause_proc_list") and sorting == last_sorting and reversed == last_reversed) {
			//? Keep the order while the list is paused
			std::unordered_map<string, size_t> positions;
			for (const auto& name : last_order) positions.emplace(name, positions.size());
			std::ranges::stable_sort(groups, {}, [&](const auto& p) {
				const auto pos = positions.find(p.name);
				return pos == positions.end() ? positions.size() : pos->second;
			});
		}
		else {
			Proc::proc_sorter(groups, sorting, reversed);
			if (sorting == "name") {
				std::ranges::stable_sort(groups, [&](const auto& a, const auto& b) {
					return reversed ? str_to_lower(a.name) > str_to_lower(b.name) : str_to_lower(a.name) < str_to_lower(b.name);
				});
			}
			last_order.clear();
			for (const auto& p : groups) last_order.push_back(p.name);
			last_sorting = sorting;
			last_reversed = reversed;
		}

		plist = std::move(groups);
		Proc::numpids = (int)plist.size();
	}

	struct columns {
		int name, cpu, mem, size;
	};

	static columns get_columns(const int width) {
		//? Spread out the columns when there is space, one space of padding on the left and three on the right (scrollbar)
		const int extra = clamp((width - 60) / 10, 0, 8);
		columns c { .name = 0, .cpu = 8 + extra, .mem = 7 + extra, .size = 11 + extra };
		c.name = max(1, width - c.cpu - c.mem - c.size - 4);
		return c;
	}

	string proc_header(const int width) {
		const auto c = get_columns(width);
		return ' ' + ljust("Program:", c.name) + rjust("Cpu%", c.cpu) + rjust("Mem%", c.mem) + rjust("Memory", c.size) + "   ";
	}

	string proc_row(const Proc::proc_info& p, const int width, const string& name_color, const string& cpu_color,
					const string& mem_color, const string& end) {
		const auto c = get_columns(width);
		const double mem_p = clamp((double)p.mem * 100 / Mem::get_totalMem(), 0.0, 100.0);
		const auto percent = [](const double value) { return value < 0.05 ? "–"s : fmt::format("{:.1f}%", value); };
		return ' ' + name_color + ljust(p.name, c.name, true) + end
			+ cpu_color + rjust(percent(p.cpu_p), c.cpu, true) + end
			+ mem_color + rjust(percent(mem_p), c.mem, true)
			+ rjust(size_string(p.mem), c.size, true) + end + "   ";
	}
}
