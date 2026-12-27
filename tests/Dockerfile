# For tests/run.sh: a compiler for the machine the tests run on.
FROM ubuntu:24.04
RUN apt-get update \
    && apt-get install -y --no-install-recommends gcc libc6-dev libcjson-dev \
    && rm -rf /var/lib/apt/lists/*
