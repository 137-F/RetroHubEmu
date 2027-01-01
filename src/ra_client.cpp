#include "ra_client.hpp"

#include <curl/curl.h>
#include <rc_api_request.h>

#include <chrono>
#include <thread>

namespace retrohub {

namespace {

size_t curlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    const size_t total = size * nmemb;
    auto* out = static_cast<std::string*>(userp);
    out->append(static_cast<const char*>(contents), total);
    return total;
}

} // namespace

RaClient::RaClient() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    client_ = rc_client_create(&RaClient::sReadMemory, &RaClient::sServerCall);
    if (client_) {
        rc_client_set_userdata(client_, this);
        rc_client_set_event_handler(client_, &RaClient::sEventHandler);
        rc_client_set_hardcore_enabled(client_, hardcoreEnabled_ ? 1 : 0);
    }
}

RaClient::~RaClient() {
    shuttingDown_ = true;
    // Wait briefly for in-flight HTTP threads before destroying rc_client
    for (int i = 0; i < 40 && activeRequests_.load() > 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (client_) {
        rc_client_destroy(client_);
        client_ = nullptr;
    }
    curl_global_cleanup();
}

void RaClient::setReadMemoryCallback(ReadMemoryFunc cb) {
    readMemoryCb_ = std::move(cb);
}

void RaClient::setLogCallback(LogFunc cb) {
    logCb_ = std::move(cb);
}

void RaClient::setResetGameCallback(ResetGameFunc cb) {
    resetGameCb_ = std::move(cb);
}

void RaClient::setHost(const std::string& hostUrl) {
    if (client_ && !hostUrl.empty()) {
        rc_client_set_host(client_, hostUrl.c_str());
    }
}

void RaClient::setHardcoreEnabled(bool enabled) {
    hardcoreEnabled_ = enabled;
    if (client_) {
        rc_client_set_hardcore_enabled(client_, enabled ? 1 : 0);
    }
}

void RaClient::setStatus(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    statusText_ = text;
}

void RaClient::log(const std::string& line) {
    if (logCb_) {
        logCb_("[RA] " + line);
    }
}

void RaClient::pushToast(const std::string& title, const std::string& subtitle, double seconds, bool isError) {
    std::lock_guard<std::mutex> lock(mutex_);
    toasts_.push_back({title, subtitle, seconds, isError});
}

void RaClient::loginWithPassword(const std::string& username, const std::string& password) {
    if (!client_ || username.empty() || password.empty()) {
        setStatus("Informe usuario e senha do RetroAchievements.");
        return;
    }
    loginPending_ = true;
    setStatus("Autenticando...");
    rc_client_begin_login_with_password(client_, username.c_str(), password.c_str(), &RaClient::sLoginCallback, this);
}

void RaClient::loginWithToken(const std::string& username, const std::string& token) {
    if (!client_ || username.empty() || token.empty()) {
        setStatus("Token ou usuario ausente.");
        return;
    }
    loginPending_ = true;
    setStatus("Conectando com token salvo...");
    rc_client_begin_login_with_token(client_, username.c_str(), token.c_str(), &RaClient::sLoginCallback, this);
}

void RaClient::logout() {
    if (client_) {
        rc_client_logout(client_);
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cachedUsername_.clear();
        cachedToken_.clear();
    }
    setStatus("Desconectado");
    log("Logout realizado.");
}

void RaClient::identifyAndLoadGame(uint32_t rcSystemId, const std::filesystem::path& romPath) {
    if (!client_ || !isLoggedIn()) {
        return;
    }
    gameLoadPending_ = true;
    const std::string pathStr = romPath.string();
    setStatus("Identificando jogo no RetroAchievements...");
    log("Calculando hash para: " + romPath.filename().string() + " (systemId=" + std::to_string(rcSystemId) + ")");
    rc_client_begin_identify_and_load_game(client_, rcSystemId, pathStr.c_str(), nullptr, 0, &RaClient::sLoadGameCallback, this);
}

void RaClient::unloadGame() {
    if (client_) {
        rc_client_unload_game(client_);
    }
    gameLoadPending_ = false;
}

void RaClient::reset() {
    if (client_) {
        rc_client_reset(client_);
    }
}

void RaClient::doFrame() {
    pumpCompletedRequests();
    if (client_) {
        rc_client_do_frame(client_);
    }
}

void RaClient::idle() {
    pumpCompletedRequests();
    if (client_) {
        rc_client_idle(client_);
    }
}

void RaClient::pumpCompletedRequests() {
    std::vector<PendingHttpResult> batch;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (completedRequests_.empty()) {
            return;
        }
        batch.swap(completedRequests_);
    }

    for (auto& res : batch) {
        if (res.callback) {
            rc_api_server_response_t response{};
            response.body = res.body.c_str();
            response.body_length = res.body.size();
            response.http_status_code = res.httpStatus;
            res.callback(&response, res.callbackData);
        }
    }
}

bool RaClient::isLoggedIn() const {
    return client_ && rc_client_get_user_info(client_) != nullptr;
}

bool RaClient::isGameLoaded() const {
    return client_ && rc_client_is_game_loaded(client_) != 0;
}

std::string RaClient::username() const {
    if (client_) {
        if (const auto* user = rc_client_get_user_info(client_)) {
            return user->display_name ? user->display_name : (user->username ? user->username : "");
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return cachedUsername_;
}

std::string RaClient::token() const {
    if (client_) {
        if (const auto* user = rc_client_get_user_info(client_)) {
            if (user->token) return user->token;
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return cachedToken_;
}

uint32_t RaClient::userScore() const {
    if (client_) {
        if (const auto* user = rc_client_get_user_info(client_)) {
            return user->score;
        }
    }
    return 0;
}

std::string RaClient::gameTitle() const {
    if (client_) {
        if (const auto* game = rc_client_get_game_info(client_)) {
            return game->title ? game->title : "";
        }
    }
    return "";
}

uint32_t RaClient::gameId() const {
    if (client_) {
        if (const auto* game = rc_client_get_game_info(client_)) {
            return game->id;
        }
    }
    return 0;
}

std::string RaClient::richPresence() const {
    if (!client_ || !isGameLoaded()) {
        return "";
    }
    char buffer[256];
    const size_t len = rc_client_get_rich_presence_message(client_, buffer, sizeof(buffer));
    return len > 0 ? std::string(buffer, len) : "";
}

std::string RaClient::statusText() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return statusText_;
}

std::vector<RaAchievementItem> RaClient::getAchievements() const {
    std::vector<RaAchievementItem> items;
    if (!client_ || !isGameLoaded()) {
        return items;
    }

    rc_client_achievement_list_t* list = rc_client_create_achievement_list(
        client_, RC_CLIENT_ACHIEVEMENT_CATEGORY_PROMOTED, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
    if (!list) {
        return items;
    }

    for (uint32_t b = 0; b < list->num_buckets; ++b) {
        const auto& bucket = list->buckets[b];
        for (uint32_t i = 0; i < bucket.num_achievements; ++i) {
            const auto* ach = bucket.achievements[i];
            if (!ach) continue;
            RaAchievementItem item;
            item.id = ach->id;
            item.points = ach->points;
            item.title = ach->title ? ach->title : "";
            item.description = ach->description ? ach->description : "";
            item.progress = ach->measured_progress;
            item.measuredPercent = ach->measured_percent;
            item.unlocked = (ach->unlocked != RC_CLIENT_ACHIEVEMENT_UNLOCKED_NONE);
            item.hardcoreUnlocked = (ach->unlocked & RC_CLIENT_ACHIEVEMENT_UNLOCKED_HARDCORE) != 0;
            item.bucketLabel = bucket.label ? bucket.label : "";
            items.push_back(std::move(item));
        }
    }

    rc_client_destroy_achievement_list(list);
    return items;
}

std::vector<RaToast> RaClient::takeToasts() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RaToast> out;
    out.swap(toasts_);
    return out;
}

uint32_t RaClient::sReadMemory(uint32_t address, uint8_t* buffer, uint32_t numBytes, rc_client_t* client) {
    auto* self = static_cast<RaClient*>(rc_client_get_userdata(client));
    if (self && self->readMemoryCb_) {
        return self->readMemoryCb_(address, buffer, numBytes);
    }
    return 0;
}

void RaClient::sServerCall(const rc_api_request_t* request, rc_client_server_callback_t callback, void* callbackData, rc_client_t* client) {
    auto* self = static_cast<RaClient*>(rc_client_get_userdata(client));
    if (self) {
        self->handleServerCall(request, callback, callbackData);
    }
}

void RaClient::handleServerCall(const rc_api_request_t* request, rc_client_server_callback_t callback, void* callbackData) {
    if (!request || !request->url || shuttingDown_.load()) {
        if (callback) {
            rc_api_server_response_t resp{};
            resp.http_status_code = RC_API_SERVER_RESPONSE_CLIENT_ERROR;
            callback(&resp, callbackData);
        }
        return;
    }

    const std::string url = request->url;
    const std::string postData = request->post_data ? request->post_data : "";
    const std::string contentType = request->content_type ? request->content_type : "application/x-www-form-urlencoded";

    activeRequests_.fetch_add(1);
    std::thread([this, url, postData, contentType, callback, callbackData]() {
        std::string body;
        long httpCode = 0;

        CURL* curl = curl_easy_init();
        if (!curl) {
            httpCode = RC_API_SERVER_RESPONSE_CLIENT_ERROR;
        } else {
            struct curl_slist* headers = nullptr;
            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (libretro+rcheevos)");
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
#if defined(_WIN32)
            curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NO_REVOKE);
#endif

            if (!postData.empty()) {
                curl_easy_setopt(curl, CURLOPT_POST, 1L);
                curl_easy_setopt(curl, CURLOPT_POSTFIELDS, postData.c_str());
                curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(postData.size()));
                const std::string ctHeader = "Content-Type: " + contentType;
                headers = curl_slist_append(headers, ctHeader.c_str());
                curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            }

            const CURLcode res = curl_easy_perform(curl);
            if (res == CURLE_OK) {
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
            } else {
                body = curl_easy_strerror(res);
                httpCode = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
            }

            if (headers) {
                curl_slist_free_all(headers);
            }
            curl_easy_cleanup(curl);
        }

        if (!shuttingDown_.load()) {
            std::lock_guard<std::mutex> lock(mutex_);
            completedRequests_.push_back({std::move(body), static_cast<int>(httpCode), callback, callbackData});
        }
        activeRequests_.fetch_sub(1);
    }).detach();
}

void RaClient::sEventHandler(const rc_client_event_t* event, rc_client_t* client) {
    auto* self = static_cast<RaClient*>(rc_client_get_userdata(client));
    if (self && event) {
        self->handleEvent(event);
    }
}

void RaClient::handleEvent(const rc_client_event_t* event) {
    switch (event->type) {
        case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
            if (event->achievement) {
                const std::string title = event->achievement->title ? event->achievement->title : "Conquista desbloqueada!";
                const std::string desc = (event->achievement->description ? std::string(event->achievement->description) : "") +
                                         " (" + std::to_string(event->achievement->points) + " pts)";
                pushToast("Conquista: " + title, desc, 5.5, false);
                log("Conquista desbloqueada: " + title);
            }
            break;
        case RC_CLIENT_EVENT_GAME_COMPLETED:
            pushToast("Jogo Concluido!", "Todas as conquistas foram obtidas.", 6.0, false);
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_SUBMITTED:
            if (event->leaderboard) {
                pushToast("Leaderboard enviado", event->leaderboard->title ? event->leaderboard->title : "", 4.0, false);
            }
            break;
        case RC_CLIENT_EVENT_RESET:
            if (resetGameCb_) {
                resetGameCb_();
            }
            pushToast("Reset necessario", "Sistema reiniciado para aplicar modo Hardcore.", 4.0, false);
            break;
        case RC_CLIENT_EVENT_SERVER_ERROR:
            if (event->server_error && event->server_error->error_message) {
                log(std::string("Erro do servidor: ") + event->server_error->error_message);
                pushToast("Erro RetroAchievements", event->server_error->error_message, 5.0, true);
            }
            break;
        case RC_CLIENT_EVENT_DISCONNECTED:
            pushToast("RetroAchievements offline", "Desbloqueios serao reenviados ao reconectar.", 4.5, true);
            break;
        case RC_CLIENT_EVENT_RECONNECTED:
            pushToast("RetroAchievements reconectado", "Sincronizacao retomada.", 3.5, false);
            break;
        default:
            break;
    }
}

void RaClient::sLoginCallback(int result, const char* errorMessage, rc_client_t* client, void* userdata) {
    auto* self = static_cast<RaClient*>(userdata);
    if (!self) return;
    self->loginPending_ = false;

    if (result == RC_OK) {
        if (const auto* user = rc_client_get_user_info(client)) {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->cachedUsername_ = user->username ? user->username : "";
            self->cachedToken_ = user->token ? user->token : "";
        }
        self->setStatus("Conectado como " + self->username());
        self->pushToast("RetroAchievements", "Conectado como " + self->username(), 3.5, false);
        self->log("Login OK: " + self->username());
    } else {
        const std::string err = errorMessage ? errorMessage : "Falha no login.";
        self->setStatus("Erro: " + err);
        self->pushToast("Falha no login RA", err, 5.0, true);
        self->log("Login falhou: " + err);
    }
}

void RaClient::sLoadGameCallback(int result, const char* errorMessage, rc_client_t* /*client*/, void* userdata) {
    auto* self = static_cast<RaClient*>(userdata);
    if (!self) return;
    self->gameLoadPending_ = false;

    if (result == RC_OK) {
        const std::string title = self->gameTitle();
        if (!title.empty()) {
            self->setStatus("Jogo RA carregado: " + title);
            self->pushToast("RetroAchievements ativo", title, 4.0, false);
            self->log("Jogo identificado: " + title + " (id=" + std::to_string(self->gameId()) + ")");
        } else {
            self->setStatus("Jogo sem conquistas cadastradas no RetroAchievements.");
        }
    } else {
        const std::string err = errorMessage ? errorMessage : "Jogo nao identificado no RA.";
        self->setStatus(err);
        self->log("Falha ao carregar jogo no RA: " + err);
    }
}

} // namespace retrohub
