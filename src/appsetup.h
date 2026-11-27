#pragma once

class Backend;
class PageRenderer;
class QQmlApplicationEngine;

// Hands the QML engine what the pages are drawn from: Poppler's renderer for
// ordinary PDFs and PDFium for dynamic XFA forms. Shared by main() and the
// tests, so a page source can't go missing from one of them.
void registerPageProviders(QQmlApplicationEngine &engine, Backend &backend, PageRenderer *renderer);
