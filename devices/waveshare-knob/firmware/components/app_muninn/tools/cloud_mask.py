#!/usr/bin/env python3
"""Make a raw 512 x 256 cloud mask from Muninn's /api/clouds JPEG, for tools/preview.c.
The knob does the same on the device (app_muninn.c), with the phone's formula (globe_cloud_mask).

    python3 tools/cloud_mask.py clouds.jpg /tmp/clouds.raw
"""
import sys

import numpy as np
from PIL import Image

im = np.asarray(Image.open(sys.argv[1]).convert("RGB").resize((512, 256), Image.BILINEAR), np.float32)
r, g, b = im[..., 0], im[..., 1], im[..., 2]
L = 0.3 * r + 0.55 * g + 0.15 * b
sat = im.max(-1) - im.min(-1)
a = np.maximum(0, (L - 130) / 90) * np.maximum(0, 1 - sat / 70)
np.clip(a * 250, 0, 255).astype(np.uint8).tofile(sys.argv[2])
