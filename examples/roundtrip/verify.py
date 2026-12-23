"""Validate the generated PDF with a reader independent of SkPDF and PDFium."""

import argparse
import unicodedata
from pathlib import Path

import pymupdf


def check(path: Path):
    with pymupdf.open(path) as document:
        if not document.is_pdf or document.page_count != 2:
            raise ValueError("Expected a two-page PDF")
        if document.metadata["title"] != "Scoop PDF round trip":
            raise ValueError("Document title is missing or incorrect")
        for index, expected in enumerate(("First office 是", "Second é")):
            page = document[index]
            if page.rect != pymupdf.Rect(0, 0, 300 + 50 * index, 180):
                raise ValueError(f"Page {index} has unexpected dimensions {page.rect}")
            # MuPDF terminates a text block with LF. Preserve spaces and internal breaks.
            actual = page.get_text().removesuffix("\n")
            if unicodedata.normalize("NFC", actual) != expected:
                raise ValueError(f"Page {index} returned {actual!r}")
            if not page.get_fonts() or not page.get_drawings() or not page.get_images():
                raise ValueError(
                    f"Page {index} is missing text, vector or image resources"
                )
            pixels = page.get_pixmap(colorspace=pymupdf.csRGB, alpha=False)
            if max(pixels.pixel(25, 96)) > 25:
                raise ValueError(f"Page {index} is missing its black vector square")
            red, green, blue = pixels.pixel(60, 120)
            if red < 230 or max(green, blue) > 25:
                raise ValueError(f"Page {index} is missing its red image")
    print(
        "MuPDF verified both pages, extracted text, drawing resources and rendered pixels"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pdf", type=Path)
    check(parser.parse_args().pdf)
