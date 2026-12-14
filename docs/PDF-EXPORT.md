# PDF export

## Single scans and documents

Choose **PDF** in **Save…** to export the current scan as a one-page
document. For several pages, toggle **PDF pages** in the result toolbar.
An existing scan becomes the first page. Each successful manual **Scan**
adds a page. Previous pages remain available if a scan fails or is
cancelled.

Select a numbered thumbnail to inspect a page. The controls below the list
move it up or down, rotate it clockwise by 90 degrees or remove it.
Closing the page list keeps the active document available. **Save…** in
document mode writes all pages in the displayed order and leaves the
document open. Closing or discarding an unsaved document asks for
confirmation. **Discard** closes the document and returns to the
single-scan workflow. The app releases a page's temporary source when the
viewer, document and background jobs no longer reference it.

## Page sizes and precision

Each page uses the delivered raster dimensions and the scan DPI of both
axes, preferring the active read-back from after the scan started when
available. A PDF point represents 1/72 inch. The dialog asks for an explicit DPI
for any missing axes and keeps available DPI values. Rotation swaps the
physical dimensions of a quarter-turned page. The PDF uses a placement
matrix to rotate without rewriting or interpolating the samples. For
large physical sizes, the PDF user unit represents the physical
dimensions within the format's limits.

**Lossless (Deflate)** preserves discrete 1-, 8- and 16-bit gray or RGB
samples. Optional **JPEG (lossy)** uses the selected quality and 8 bits per
channel. The dialog discloses JPEG compression, 16-bit precision reduction
and 1-bit expansion where applicable. Existing compatible ICC profile
bytes are embedded for each image when the profile option is selected.
The writer does not apply color transforms. [PDF 1.7 raster image specification](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/pdfreference1.7old.pdf#page=340)

## Export and storage

The exporter uses the same validated page leases, row decoder and atomic
publication code as image export. It compresses one page at a time in a
background task and tracks progress by rows. The working raster buffer is
bounded to one row, with a 16 MiB row limit. The document view uses
bounded raster tiles for the selected page and small thumbnails for the
page list. A PDF failure or cancellation keeps the sources and any
existing destination file. The finished PDF is published only after the
complete file has been written and synced.

PNG/TIFF/JPEG saving remains available for standalone results. PDF
compression choices and the destination folder are remembered by the Save
dialog. When a scan lacks DPI, enter the missing resolution for that
export.

[Phase 5 verification and Release build](PHASE-5-ACCEPTANCE.md)
