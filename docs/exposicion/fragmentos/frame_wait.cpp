// buffer_pool_manager.cpp
FrameId BufferPoolManager::AcquireFrameBlocking(
        std::unique_lock<std::mutex>& lock) {
    const auto deadline =
        @@std::chrono::steady_clock::now() + fetch_timeout_;@@       // 5 s
    for (;;) {
        if (const auto frame_id = TryAcquireFrame(); frame_id.has_value())
            return *frame_id;
        if (fetch_timeout_.count() == 0 ||
            @@!frame_available_.wait_until(lock, deadline, [this] {@@
                @@return !free_frames_.empty() || replacer_.Size() > 0;@@
            }))
            @@throw StorageError("No hay frames disponibles ...");@@
    }
}
// FetchPage, al despertar: si otro hilo ya cargo la pagina, devuelve
// el frame y vuelve a buscar (nunca dos frames para una pagina).
