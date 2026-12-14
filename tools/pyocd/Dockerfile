FROM python:3.12-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    PIP_NO_CACHE_DIR=1

# USB & HID libraries for CMSIS-DAP v2 (bulk/libusb) and v1 (HID), plus usbutils for lsusb
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    libhidapi-hidraw0 \
    libhidapi-libusb0 \
    libusb-1.0-0 \
    usbutils \
    && rm -rf /var/lib/apt/lists/*

# Install pyOCD
RUN pip install --upgrade pip && \
    pip install pyocd

# Fetch CMSIS-Pack index and install the Nations N32G45x Device Family Pack (covers N32G452RBL7)
RUN pyocd pack update && \
    pyocd pack install n32g452rb

WORKDIR /workspace

ENTRYPOINT ["pyocd"]
CMD ["--help"]
