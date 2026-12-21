FROM python:3.13-alpine
RUN adduser -D -H -u 10001 collector && mkdir /data && chown collector /data
COPY collector.py /app/collector.py
USER collector
ENV CRASH_DATA=/data CRASH_HOST=0.0.0.0 CRASH_ADMIN_HOST=0.0.0.0 PYTHONDONTWRITEBYTECODE=1
VOLUME /data
CMD ["python3", "/app/collector.py"]
