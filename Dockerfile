# syntax=docker/dockerfile:1

# 1. 构建极简前端（Vue 3 + Tailwind CSS v4）
FROM node:24-bookworm-slim AS web-builder
WORKDIR /build/web
COPY web/package.json web/package-lock.json ./
RUN npm ci --no-audit --no-fund
COPY web/ ./
RUN npm run build

# 2. 构建服务端并裁剪开发依赖
FROM node:24-bookworm-slim AS server-builder
WORKDIR /build/server
COPY server/package.json server/package-lock.json ./
RUN npm ci --no-audit --no-fund
COPY server/tsconfig.json ./
COPY server/src ./src
RUN npm run build && npm prune --omit=dev

# 3. 精简生产运行时镜像（非 root、只读程序文件、/healthz 健康检查）
FROM node:24-bookworm-slim AS runtime
ENV NODE_ENV=production \
    HOST=0.0.0.0 \
    PORT=8080 \
    DATA_DIR=/app/server/data \
    WEB_DIST=/app/web/dist

WORKDIR /app/server
COPY --from=server-builder --chown=root:root /build/server/package.json ./package.json
COPY --from=server-builder --chown=root:root /build/server/dist ./dist
COPY --from=server-builder --chown=root:root /build/server/node_modules ./node_modules
COPY --from=web-builder --chown=root:root /build/web/dist /app/web/dist

RUN mkdir -p /app/server/data \
    && chown node:node /app/server/data \
    && chmod 0700 /app/server/data

USER node
EXPOSE 8080
VOLUME ["/app/server/data"]

HEALTHCHECK --interval=30s --timeout=5s --start-period=15s --retries=3 \
  CMD ["node", "-e", "fetch('http://127.0.0.1:' + (process.env.PORT || 8080) + '/healthz').then(r => process.exit(r.ok ? 0 : 1), () => process.exit(1))"]

CMD ["node", "dist/index.js"]
