# CoreIoT Configuration

This directory contains the CoreIoT configuration files used in the Industrial Equipment Monitoring project.

## Configuration Files

| File | Description |
| --- | --- |
| [Industrial_Equipment_Monitoring.json](Industrial_Equipment_Monitoring.json) | Final monitoring and control dashboard |
| [Root_Rule_Chain.json](Root_Rule_Chain.json) | Telemetry processing and device-specific message routing |
| [FAN_Rule_Chain.json](FAN_Rule_Chain.json) | FAN monitoring, temperature alarms and protection logic |
| [PUMP_Rule_Chain.json](PUMP_Rule_Chain.json) | PUMP monitoring, temperature alarms and protection logic |
| [fan_protection_preview_v6.json](fan_protection_preview_v6.json) | Custom FAN control and protection widget |

## Platform Features

- Real-time temperature and vibration monitoring.
- FAN TinyML classification visualization.
- Remote FAN PWM and PUMP on/off control through RPC.
- Device connection and protection status monitoring.
- High-temperature alarms and alarm history.
- Email notifications for newly created temperature alarms.
- Protection reset with device acknowledgment.

## Device Configuration

| Device | Role |
| --- | --- |
| YOLO_FAN_NODE | FAN monitoring and PWM control |
| YOLO_PUMP_NODE | PUMP monitoring and on/off control |

Both devices communicate with the PC gateway through BLE. The gateway exchanges telemetry and RPC commands with CoreIoT through MQTT.

## Import Instructions

1. Sign in to CoreIoT using a tenant administrator account.
2. Create or identify the MQTT gateway and the FAN and PUMP devices.
3. Import the custom FAN widget.
4. Import the FAN and PUMP rule chains.
5. Back up the existing root rule chain.
6. Import the project root rule chain.
7. Reconfigure rule chain references to match the imported FAN and PUMP rule chains.
8. Verify message routing before activating the imported root rule chain.
9. Import the dashboard.
10. Update entity aliases, device IDs and RPC targets to match the current tenant.
11. Configure the gateway access token locally.
12. Verify telemetry, RPC commands, alarms and protection status before enabling physical loads.

## Protection and Alarms

| Alarm Type | Severity |
| --- | --- |
| FAN_HIGH_TEMPERATURE | Warning |
| PUMP_HIGH_TEMPERATURE | Warning |

The project uses a high-temperature threshold of 45 degrees Celsius and a recovery temperature of 40 degrees Celsius.

Protection reset requires additional device-side conditions and acknowledgment. Clearing an alarm does not automatically unlock the equipment.

TinyML classification is used for FAN condition monitoring and is not an automatic shutdown trigger.

## Email Notifications

Notification templates, recipients and notification rules must be configured separately in CoreIoT.

1. Open Notification Center.
2. Configure the email notification template.
3. Select the intended recipients.
4. Create an alarm-triggered notification rule.
5. Select the corresponding FAN or PUMP alarm type.
6. Select Warning severity and the Alarm created trigger.
7. Verify email delivery using a controlled test.

A new alarm event can trigger another notification after the previous alarm has been cleared. Repeated telemetry updates to an existing alarm do not automatically generate new emails.

## Deployment Notes

- Exported entity identifiers are specific to the original tenant and may require reassignment.
- Access tokens, passwords and mail credentials must be configured locally.
- Importing configuration files does not automatically restore notification settings.
- Validate all imported configurations before operating physical equipment.

## References

The following ThingsBoard documentation provides technical references for corresponding platform features.

- [Widgets Library](https://thingsboard.io/docs/reference/widgets/widget-library/)
- [Dashboards](https://thingsboard.io/docs/user-guide/dashboards/)
- [Rule Engine](https://thingsboard.io/docs/user-guide/rule-engine/)
- [Notification Rule Triggers](https://thingsboard.io/docs/reference/notification-system/rule-triggers/)
