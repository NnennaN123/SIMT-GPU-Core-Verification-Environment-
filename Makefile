# Free toolchain: Verilator (pip install verilator), Perl, Bash. No license needed.
VERILATOR ?= verilator
RTL_SRC   ?= ../tiny-gpu/src
RTL       := build/rtl

.PHONY: rtl lint clean
rtl:
	perl tools/strip_trailing_commas.pl $(RTL) $(RTL_SRC)/*.sv

lint: rtl
	$(VERILATOR) --lint-only -Wno-fatal -Wno-PINMISSING -Wno-WIDTHTRUNC \
	  -Wno-CASEINCOMPLETE --top-module gpu $(RTL)/*.sv

clean:
	rm -rf build
