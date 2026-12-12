# Moodify Discord bot image. The bot token is never baked in: pass
# DISCORD_BOT_TOKEN (and ALLOWED_GUILD_IDS) at run time with --env-file.
# Without a token the container exits at once with a clear message.

ARG NODE_IMAGE=node:22-alpine

FROM ${NODE_IMAGE} AS deps
WORKDIR /app
COPY package.json package-lock.json ./
RUN npm ci --omit=dev --no-audit --no-fund

# yt-dlp standalone musl build, pinned and checked against its published
# SHA-256. Bump YTDLP_VERSION and the sums together (see SHA2-256SUMS on the
# release page) when YouTube breaks the pinned version.
FROM alpine:3 AS ytdlp
ARG TARGETARCH
ARG YTDLP_VERSION=2026.12.06
ARG YTDLP_SHA256_AMD64=de21a46c4d117fcf3f5385772a25e906923718a0d9540a5826abb8c77eeead80
ARG YTDLP_SHA256_ARM64=cec99908fc61561d909a8b36fba78c089eb95594ffb23d58778378526e76ff47
RUN set -eu; \
    case "${TARGETARCH:-amd64}" in \
      amd64) asset=yt-dlp_musllinux; sum="$YTDLP_SHA256_AMD64" ;; \
      arm64) asset=yt-dlp_musllinux_aarch64; sum="$YTDLP_SHA256_ARM64" ;; \
      *) echo "unsupported arch ${TARGETARCH}"; exit 1 ;; \
    esac; \
    wget -q -O /yt-dlp "https://github.com/yt-dlp/yt-dlp/releases/download/${YTDLP_VERSION}/${asset}"; \
    echo "${sum}  /yt-dlp" | sha256sum -c -; \
    chmod 0755 /yt-dlp

FROM ${NODE_IMAGE}
# ffmpeg is only the fallback for videos without an opus stream.
RUN apk add --no-cache ffmpeg ca-certificates
COPY --from=ytdlp /yt-dlp /usr/local/bin/yt-dlp
WORKDIR /app
COPY --from=deps /app/node_modules ./node_modules
COPY package.json ./
COPY src ./src
RUN mkdir -p /app/data && chown node:node /app/data
USER node
ENV NODE_ENV=production \
    BOT_HOST=0.0.0.0 \
    BOT_PORT=7837 \
    BOT_DATA_DIR=/app/data
EXPOSE 7837
VOLUME ["/app/data"]
CMD ["node", "--max-old-space-size=64", "src/index.js"]
