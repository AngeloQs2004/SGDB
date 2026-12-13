// src/storage/table_heap.cpp (recortado)
RecordId TableHeap::InsertRecord(const Record& record) {
    const PageId last_page_id = catalog_.LastTablePageId();
    @@if (const auto slot = TryInsertInto(last_page_id, bytes))@@
        return RecordId{last_page_id, *slot};    // caso comun: 1 pagina

    PageId page_id = catalog_.FirstTablePageId();
    @@while (page_id != kInvalidPageId) {@@                 // ultima llena: recorre
        if (page_id != last_page_id)                    // TODA la cadena
            if (const auto slot = TryInsertInto(page_id, bytes))
                return RecordId{page_id, *slot};
        page_id = TablePage(Fetch(page_id)).NextPageId();
    @@}@@
    const PageId fresh = AppendPage();                  // todas llenas: crece
    return RecordId{fresh, *TryInsertInto(fresh, bytes)};
}
