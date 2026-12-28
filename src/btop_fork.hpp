// SPDX-License-Identifier: Apache-2.0
//
// Everything specific to this fork lives in btop_fork.{hpp,cpp}. Upstream files only get small
// hooks calling into this namespace, to keep merges from upstream simple. See FORK.md

#pragma once

#include <string>
#include <vector>

#include "btop_shared.hpp"

namespace Fork {
	//* ---------------------------------------------- Layout ----------------------------------------------

	//* True if mem and cpu boxes should share the top row (mem to the right), valid while Draw::calcSizes() has set the shown boxes
	bool mem_beside_cpu();

	//* Override position and size of a box when mem_beside_cpu() is true, otherwise does nothing.
	//* Must be called in this order, after the default geometry is set and before anything derived from it
	//* If clean_ui() is true the net and gpu boxes are placed in a strip between the cpu/mem boxes and the proc box
	void place_cpu();
#ifdef GPU_SUPPORT
	void place_gpus();
#endif
	void place_mem();
	void place_net();
	void place_proc();

	//* Minimum height for <boxes>, <height> is what the original layout needs
	int min_height(const std::string& boxes, int height);

	//* False if the cpu box is too narrow to fit the item on its title line
	bool clock_fits();
	bool battery_fits();

	//* False if the cpu box is too narrow for the inline gpu info
	bool gpu_info_fits();

	//* ---------------------------------------------- Clean UI --------------------------------------------

	bool clean_ui();

	//* True if the simplified version of the box should be used instead of the original
	bool clean_cpu();

	//* Outline, replaces the box created in Draw::calcSizes()
	std::string cpu_box();

	//* Replacement for Cpu::draw()
	std::string draw_cpu(
		const Cpu::cpu_info& cpu,
	#ifdef GPU_SUPPORT
		const std::vector<Gpu::gpu_info>& gpus,
	#endif
		bool data_same
	);

	//* True if the box is in the strip, which only has space for the simplified version
	bool clean_net();
	bool clean_gpu(unsigned long index);

	//* Remove loopback from the candidates for the default network interface, unless there is nothing else.
	//* It can still be selected manually or with "net_iface"
	void drop_loopback(std::vector<std::string>& interfaces);

	//* Replacement for Net::draw()
	std::string draw_net(const Net::net_info& net, bool data_same);

#ifdef GPU_SUPPORT
	//* Replacement for Gpu::draw(), <index> is the position among the shown gpu boxes
	std::string draw_gpu(const Gpu::gpu_info& gpu, unsigned long index, bool force_redraw, bool data_same);
#endif

	//* False if the button on the top line of the proc box should be hidden, also removes the mouse mapping in that case.
	//* Options that are <active> are always visible
	bool show_button(const std::string& key, bool active);

	//* --------------------------------------------- Processes ---------------------------------------------

	//* True if processes should be merged by name and only name, cpu and memory shown. Has priority over tree view
	bool grouped_view();

	//* Replacement for reading "proc_tree" directly
	bool tree_view();

	//* Handles the "v" key, and "e" while in grouped view. Returns true if key was used
	bool toggle_view(std::string_view key);

	//* Available and current sorting, limited to the visible columns in grouped view
	const std::vector<std::string>& sort_options();
	const std::string& sorting();

	//* Merge processes belonging to the same app and drop kernel threads, no-op if not in grouped view
	void group_processes(std::vector<Proc::proc_info>& plist);

	//* True if <key> acts on a process while the "Other" row is selected, which isn't one
	bool blocked_by_other(std::string_view key);

	//* Column titles, <width> is the width inside of the proc box
	std::string proc_header(int width);

	//* One line in the list
	std::string proc_row(const Proc::proc_info& p, int width, const std::string& name_color, const std::string& cpu_color,
						 const std::string& mem_color, const std::string& end);
}
