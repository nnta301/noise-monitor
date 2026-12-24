FROM python:3.12-slim
WORKDIR /src
COPY shared shared
COPY backend/pyproject.toml backend/README.md backend/
COPY backend/noise_monitor backend/noise_monitor
RUN pip install --no-cache-dir ./backend && rm -rf /src \
    && useradd --system app && install -d -o app /data
WORKDIR /data
USER app
VOLUME /data
CMD ["uvicorn", "noise_monitor.app:create_app", "--factory", "--host", "0.0.0.0", "--port", "8000"]
