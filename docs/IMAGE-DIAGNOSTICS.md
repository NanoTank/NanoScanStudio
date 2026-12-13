# Image diagnostics

Open **Histogram and clipping** in the Scan Result toolbar to show the
panel. Its visibility preference applies to the next result and is
saved in application settings. The scan metadata below the canvas
shows the actual raster dimensions and native bit depth, and the
reported DPI where available.

The channel control offers overlaid RGB distributions, red, green,
blue and derived brightness for color scans. A grayscale scan shows
its grayscale distribution. The histogram plots counts on a linear
vertical scale and sample levels on the horizontal scale. The overlay
normalizes the three series to a shared maximum. The plot groups
adjacent 16-bit levels into 256 display bins. Each underlying count
is kept at the original 1-, 8- or 16-bit precision.

## Brightness and clipping

Brightness uses the weighted device sample codes
`Y′ = 0.2126 R + 0.7152 G + 0.0722 B`, rounded to the nearest
integer with ties rounded up. It uses the input code range for
8- and 16-bit data. For binary RGB, the weighted value is scaled
to 0–255 before rounding so the channel combinations remain distinct.
The coefficients come from BT.709. Scanner code values may have a
device-dependent response, so this is a code-value brightness
diagnostic rather than a calibrated luminance measurement.
[ITU-R BT.709-6, Table 3](https://www.itu.int/dms_pubrec/itu-r/rec/bt/r-rec-bt.709-6-201506-i%21%21pdf-e.pdf#page=6)

Black and white percentages use the count at 0 and at the native
maximum divided by the number of pixels **in that channel**, times
100. The table reports each RGB channel separately. The grayscale
row uses the same denominator. Tooltips show the exact counts and
levels. For 1-bit scans these percentages show the two available
levels. Intentional pure white or black regions can have high
percentages. Neither the histogram nor the percentages change samples.

## Work and lifetime

Analysis visits every source pixel in the validated read-only page.
The renderer and analysis share the decoder for packed sample groups,
grayscale bit polarity, channel order and 16-bit byte order.
Analysis reads only the used samples, skipping stride padding and
unused bits at row ends. It matches separate color planes by position
even if the frames arrived in a different order.

One low-priority worker runs independently of the display tiles.
A color histogram uses up to 2 MiB of 64-bit counters and up to
192 KiB of read-ahead buffers. Processing checks cancellation between
groups of up to 4096 pixels and uses bounded positional reads. The
display groups counts directly from the histogram in memory.

Hiding the panel or leaving the result tab cancels unfinished work.
A completed histogram can be reused while the same result is held,
including after zoom, pan or channel changes. Discarding or replacing
the page releases its counts and invalidates the running request.
An obsolete worker releases its page when it stops. Only one
calculation per panel can be active, and the panel starts work on
the latest visible result after an obsolete request has returned.
