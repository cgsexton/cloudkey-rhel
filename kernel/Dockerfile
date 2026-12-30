FROM debian:13-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
    bc bison build-essential ca-certificates device-tree-compiler flex \
    gcc-aarch64-linux-gnu libelf-dev libssl-dev python3 && \
    rm -rf /var/lib/apt/lists/*
WORKDIR /work
