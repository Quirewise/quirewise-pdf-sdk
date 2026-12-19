# Single version axis for the PDF SDK.
#
# view, render and raster ship together: one repository, one version, one CI
# run. Their *ABI* versions stay independent and live in the public headers
# (QUIREWISE_PDF_VIEW_ABI_VERSION, QUIREWISE_PDF_RENDER_ABI_VERSION /
# QW_PDF_DISPLAY_LIST_VERSION, QUIREWISE_PDF_RASTER_ABI_VERSION).
set(QUIREWISE_PDF_SDK_VERSION 0.65.0)
