# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Root Makefile — Kria KV260 / K26C Architecture, Latency & Datapath Benchmark Suite
BOARD ?= kv260
BOARD_DIR ?= ~/kv260_k26c_bench
PYTHON ?= python3

.PHONY: help deploy build-board live-ui benchmark-live benchmark-full benchmark-stat report check

help:
	@echo "Kria KV260 / K26C Architecture Benchmark Suite"
	@echo "  make deploy          Sync sources, dist package & R5F ELF to $(BOARD):$(BOARD_DIR)"
	@echo "  make build-board     Compile kmod, C/C++/ASM benchmarks & HDMI 3D viz on KV260"
	@echo "  make live-ui         Start synchronized 1080p HDMI + Webserver Cockpit (cpu0-1)"
	@echo "  make benchmark-live  Run Modules 01-10 live on HDMI + Webserver (cpu2-3 + Dual R5F)"
	@echo "  make benchmark-full  Run clean baseline (01-07) + frontend overhead (08) on KV260"
	@echo "  make benchmark-stat  Run N=100 statistical campaign (PF0 + PF3) on KV260"
	@echo "  make report          Generate 12 200-DPI plots & docs/FINAL_REPORT_K26C.md (strict)"
	@echo "  make check           Validate all relative Markdown links across the repository"

deploy:
	ssh $(BOARD) "mkdir -p $(BOARD_DIR)"
	scp -r CMakeLists.txt Makefile hardware firmware benchmarks engine web os tools analysis $(BOARD):$(BOARD_DIR)/
	ssh $(BOARD) "chmod +x $(BOARD_DIR)/os/scripts/*.sh $(BOARD_DIR)/hardware/package/*.sh $(BOARD_DIR)/benchmarks/*/*.sh"

build-board:
	ssh $(BOARD) "cd $(BOARD_DIR)/hardware/driver && make && cd $(BOARD_DIR) && mkdir -p build && cd build && cmake .. && make -j4 && cd $(BOARD_DIR)/engine && make PLATFORM=mali"

live-ui:
	ssh $(BOARD) "bash $(BOARD_DIR)/os/scripts/start_live_ui.sh"

benchmark-live:
	ssh $(BOARD) "bash $(BOARD_DIR)/os/scripts/start_live_ui.sh && bash $(BOARD_DIR)/os/scripts/run_live_suite.sh --target all --profile live"

benchmark-full:
	ssh $(BOARD) "bash $(BOARD_DIR)/os/scripts/run_full_campaign.sh $(BOARD_DIR)/data/measured/20261224_k26c"

benchmark-stat:
	ssh $(BOARD) "bash $(BOARD_DIR)/os/scripts/run_statistical_campaign.sh --runs 100 --out $(BOARD_DIR)/data/measured/20261224_k26c_stat_N100"

report:
	$(PYTHON) analysis/evaluate_k26c.py --input data/measured/20261224_k26c_stat_N100 --assets docs/assets --report docs/FINAL_REPORT_K26C.md --processed data/processed --strict

check:
	$(PYTHON) tools/check_links.py
