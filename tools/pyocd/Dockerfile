FROM python:3.12-slim AS pyocd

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

# ARM Cortex-M4F firmware build toolchain stage (reuses the cached NSING.N32G45x_DFP pack)
FROM pyocd AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
    gcc-arm-none-eabi \
    libnewlib-arm-none-eabi \
    make \
    && rm -rf /var/lib/apt/lists/*

# Extract CMSIS core/device headers and startup sources from the installed N32G45x pack
RUN python3 -c "import glob, zipfile; p = glob.glob('/root/.local/share/cmsis-pack-manager/NSING/N32G45x_DFP/*.pack')[0]; zipfile.ZipFile(p).extractall('/opt/n32g45x-dfp')"

ENV N32G45X_DFP=/opt/n32g45x-dfp

WORKDIR /workspace

ENTRYPOINT ["make"]
CMD ["-C", "firmware"]

# Lightweight dfu-util stage for USB DFU 1.1 flashing (reuses cached pyocd base)
FROM pyocd AS dfu

RUN apt-get update && apt-get install -y --no-install-recommends \
    dfu-util \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /workspace

ENTRYPOINT ["dfu-util"]
CMD ["--list"]
