FROM alpine:3.23.5 AS builder

RUN apk add --no-cache gcc musl-dev make linux-headers

WORKDIR /src
COPY src/ src/
COPY Makefile .

RUN make CC=gcc \
    CFLAGS="-Wall -Wextra -Wpedantic -Werror -std=gnu11 -O2 -D_GNU_SOURCE -static" \
    LDFLAGS="-pthread -static" \
    BUILD_DIR=build \
    && strip build/navio

FROM scratch
COPY --from=builder /src/build/navio /navio
