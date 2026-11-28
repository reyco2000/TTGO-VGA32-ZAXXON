# PC build of the Zaxxon port kit reference harness
CC      ?= cc
CFLAGS  ?= -O2 -std=c99 -Wall -Wextra
SRC      = z80.c zaxxon_machine.c zaxxon_video.c

all: pc_sim

pc_sim: pc_sim.c $(SRC) z80.h zaxxon_machine.h zaxxon_video.h
	$(CC) $(CFLAGS) -o $@ pc_sim.c $(SRC)

# same, recording every executed instruction address (for checking the disassembly)
pc_sim_cov: pc_sim.c $(SRC)
	$(CC) $(CFLAGS) -DCOVERAGE -o $@ pc_sim.c $(SRC)

# run the attract mode for 30 s and write a screenshot every 2.5 s
demo: pc_sim
	mkdir -p shots && ./pc_sim ../roms 1800 150 shots/attract

clean:
	rm -f pc_sim pc_sim_cov
	rm -rf shots
