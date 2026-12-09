# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy

ifeq ($(origin CXX),default)
CXX := aarch64-linux-gnu-g++
endif
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pthread

all: indrad

ui_asset.hpp: ui.html
	{ printf 'static const char UI_HTML[] = R"INDRA_UI('; cat ui.html; printf ')INDRA_UI";\n'; } > $@

indrad: main.cpp http_util.hpp sys_api.hpp ui_asset.hpp
	$(CXX) $(CXXFLAGS) -o $@ main.cpp

clean:
	rm -f indrad ui_asset.hpp
