#ifndef NOTIFICATIONS_H
#define NOTIFICATIONS_H

#include "esp_err.h"
#include "monitoring.h"

esp_err_t notify_send_gmail(const alert_event_t *ev);
esp_err_t notify_send_telegram(const alert_event_t *ev);
esp_err_t notify_send_discord(const alert_event_t *ev);
void notify_dispatch_all(const alert_event_t *ev);

#endif /* NOTIFICATIONS_H */