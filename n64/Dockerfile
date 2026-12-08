# The console build's toolchain, on top of libdragon's image (libdragon-sdk:latest, built locally: see
# ../sm64-splitscreen-online or balatro-64's README), plus what the decomp's build uses:
# - gcc-mips-linux-gnu and binutils-mips-linux-gnu: the cross compiler the decomp's GCC build is made
#   for (its Makefile prefers mips-linux-gnu-); libdragon's mips64-elf one built a ROM that hung at boot.
# - bsdextrautils: hexdump, which converts the sound bank to C.
FROM libdragon-sdk:latest
RUN apt-get update && apt-get install -y --no-install-recommends \
        bsdextrautils gcc-mips-linux-gnu binutils-mips-linux-gnu && \
    rm -rf /var/lib/apt/lists/*
WORKDIR /src
