FROM node:22-alpine AS build
WORKDIR /app
COPY dashboard/package.json dashboard/package-lock.json ./
# npm skips a platform package that fails to download without an error, so load
# the native packages here and try again; a broken layer must never be cached.
RUN for i in 1 2 3; do \
      npm ci && node -e "Promise.all([import('rolldown'), import('lightningcss')]).catch(() => process.exit(1))" && exit 0; \
    done; exit 1
COPY dashboard/ ./
ARG DEVICE_ID
# Same origin as the page; the proxy adds the read key, so it is never bundled.
RUN VITE_API_BASE_URL= VITE_READ_KEY= VITE_DEVICE_ID="$DEVICE_ID" npm run build

FROM caddy:2-alpine
COPY deploy/Caddyfile /etc/caddy/Caddyfile
COPY --from=build /app/dist /srv
CMD ["sh", "-c", "DASHBOARD_PASSWORD_HASH=$(caddy hash-password --plaintext \"$DASHBOARD_PASSWORD\") exec caddy run --config /etc/caddy/Caddyfile"]
