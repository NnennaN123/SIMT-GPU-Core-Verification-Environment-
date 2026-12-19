# Free toolchain: Verilator (pip install verilator), Perl, Bash. No license needed.
VERILATOR ?= verilator
RTL_SRC   ?= tiny-gpu/src
RTL       := build/rtl

SEED   ?= 1
MAXLAT ?= 3

.PHONY: rtl lint sim clean
rtl:
	perl tools/strip_trailing_commas.pl $(RTL) $(RTL_SRC)/*.sv
regress:
	perl tools/regress.pl 50

lint: rtl
	$(VERILATOR) --lint-only -Wno-fatal -Wno-PINMISSING -Wno-WIDTHTRUNC \
	  -Wno-CASEINCOMPLETE --top-module gpu $(RTL)/*.sv

sim: rtl
	$(VERILATOR) --cc --exe --build --trace -Wno-fatal -Wno-lint --top-module gpu \
	  -Mdir build/obj $(RTL)/*.sv tb/tb_gpu.cpp -o sim
	mkdir -p logs
	./build/obj/sim +seed=$(SEED) +maxlat=$(MAXLAT)

coverage: rtl
	$(VERILATOR) --cc --exe --build --trace --coverage -Wno-fatal -Wno-lint --top-module gpu \
	  -Mdir build/cov $(RTL)/*.sv tb/tb_gpu.cpp -o sim
	mkdir -p logs
	rm -f logs/cov_*.dat
	-./build/cov/sim +seed=$(SEED) +maxlat=$(MAXLAT)
	perl tools/cov_report.pl docs/COVERAGE.md

clean:
	rm -rf build

