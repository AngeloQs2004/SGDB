// src/storage/disk_manager.cpp
void DiskManager::Flush() {
    if (header_dirty_)
        WriteHeader();
    @@file_.flush();@@          // del buffer del proceso al sistema operativo
    if (!file_)
        throw StorageError("No se pudo sincronizar ...");
}                           // no hay fsync: el SO puede tener la pagina en cache
