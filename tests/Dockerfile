FROM debian:bookworm-slim
RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -qq --no-install-recommends cmake g++ libglib2.0-dev pkg-config qt6-base-dev >/dev/null
RUN apt-get install -qq --no-install-recommends make >/dev/null
WORKDIR /src
COPY . .
RUN cmake -S riox -B build && cmake --build build -j 4 && ctest --test-dir build --output-on-failure
RUN QT_QPA_PLATFORM=offscreen timeout 3 build/Riox || test $? -eq 124
