#!/bin/bash
# T7 of build_and_checks: source this file in a scratch clone, never in a real checkout.
# fault NAME : put one fault into the current clone
A=CM4/application/source
fault() { case $1 in
ab_host) sed -i 's/(scan->sequence\[i\] > scan->sequence\[scan->newest\])/(scan->sequence[i] < scan->sequence[scan->newest])/' $A/ab_record.c;;
history_host) sed -i 's|return (seq - 1u) / EVENTS_PER_SECTOR;|return seq / EVENTS_PER_SECTOR;|' $A/event_history.c;;
machine_rules_host) sed -i '/\[machine_message_GO_TO_ON\]/s/{ IN(STANDBY), /{ IN(STANDBY) | IN(OFF), /' $A/machine.c;;
task_message_host) sed -i 's/urgent ? 0u : TASK_QUEUE_URGENT/urgent ? 0u : 0u/' $A/task_message.c;;
bit_names) sed -i 's/"V_PS over-voltage"/"V_PS overvoltage"/' $A/interlock_text.c;;
control) echo '# ds.tx(5, 0)' >> Documents_Tools/scripts/stats.py;;
machine_states) printf 'float t7_fault(void);\nfloat t7_fault(void)\n{\n    return REGS.byName.V_PS_MEAS;\n}\n' >> $A/machine.c;;
notify) printf 'void t7_fault(void)\n{\n    xTaskNotify(xCreatedNoTask, 1u, eSetBits);\n}\n' > $A/t7_fault.c;;
ownership) printf 'void t7_fault(void)\n{\n    SHARED.vout_setpoint = 1.0f;\n}\n' > $A/t7_fault.c;;
ports) sed -i '0,/| 22008 |/s//| 22007 |/' Documents_Tools/features/FEATURES.md;;
make_image) sed -i 's/if crc32(payload) != pcrc:/if False:/' Documents_Tools/scripts/make_image.py;;
waveform) sed -i 's/return a + (b - a) \* frac;/return a + (b - a) * 0.0f * frac;/' CM7/application/source/waveform.c;;
duty_resolution) sed -i 's/command->cmp_trail_base + applied)/command->cmp_trail_base + applied + 1)/' CM7/application/source/duty_modulator.c;;
panel_tp8) sed -i 's/The %s took the control. This panel/The %s has the control. This panel/' $A/control_panel.c;;
panel_t2) sed -i '/\[machine_message_GO_TO_ON\]/s/check_on, /NULL,     /' $A/machine.c;;
panel_t3) sed -i 's/    if (window_too_small())/    if (false \&\& window_too_small())/' $A/control_panel.c;;
panel_p3c) sed -i 's/THE ADC STOPPED/THE ADC HALTED/' $A/control_panel.c;;
panel_history) sed -i 's/H history/H events/' $A/control_panel.c;;
esac; }
