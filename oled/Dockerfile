FROM debian:13-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential g++-aarch64-linux-gnu file && \
    rm -rf /var/lib/apt/lists/*
