FROM alpine:3.21 AS builder
RUN apk add --no-cache cmake make g++ gcc qt6-qtbase-dev qt6-qtwebsockets-dev openssl-dev
WORKDIR /app
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DDRISHTI_BUILD_APP=OFF -DDRISHTI_BUILD_SERVER=ON -DDRISHTI_BUILD_TESTS=OFF
RUN cmake --build build -j2

FROM alpine:3.21
RUN apk add --no-cache libstdc++ libgcc openssl qt6-qtbase qt6-qtbase-gui qt6-qtwebsockets
WORKDIR /app
COPY --from=builder /app/build/src/server/DrishtiRelay /usr/local/bin/DrishtiRelay
EXPOSE 47800
ENTRYPOINT ["DrishtiRelay"]
