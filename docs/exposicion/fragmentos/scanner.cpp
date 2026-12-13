// storage_engine.hpp / .cpp
class TableScanner {
    const TableStore& store_;
    @@std::shared_lock<std::shared_mutex> lock_;@@      // lock de tabla, compartido
    @@PageId next_page_;@@                              // cursor propio del hilo
    std::uint64_t pages_read_ = 0;
};

TableScanner::TableScanner(const TableStore& store)
    @@: store_(store), lock_(store.LockShared()),@@
      next_page_(store.Heap().FirstPageId()) {}

bool TableScanner::NextBatch(std::vector<Tuple>& batch) {
    batch.clear();
    @@while (next_page_ != kInvalidPageId) {@@       // una ida al pool por pagina
        @@next_page_ = store_.Heap().ForEachRecordInPage(next_page_,@@
            @@[&](RecordId, Record r) { batch.push_back(store_.ToTuple(r)); });@@
        ++pages_read_;
        if (!batch.empty()) return true;
    }
    return false;
}
