// SPDX-License-Identifier: GPL-2.0-only
/*
 * Xiaomi thermal interface: /sys/class/thermal/thermal_message
 *
 * mi_thermald exchanges its state with other processes through these files and
 * caps the CPU clusters through cpu_limits. Based on the driver by the Xiaomi
 * thermal team, reworked to be built in: it follows cpufreq policies as they
 * appear instead of expecting them at load time.
 */

#include <linux/cpufreq.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/init.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pm_qos.h>
#include <linux/soc/qcom/panel_event_notifier.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>

#include "thermal_core.h"

#define MI_THERMAL_STR_LEN	128
#define PANEL_RETRY_MAX		24

struct mi_cpu_limit {
	struct cpufreq_policy *policy;
	struct freq_qos_request req;
	unsigned int lowest;
};

/* Indexed by the first CPU of each policy */
static struct mi_cpu_limit cpu_limit[NR_CPUS];
static DEFINE_MUTEX(cpu_limit_lock);
static DEFINE_MUTEX(str_lock);

static struct device *mi_thermal_dev;
static const char *board_sensor = "invalid";
static int screen_state;
static void *panel_cookie;
static int panel_retries;

static void mi_thermal_policy_add(struct cpufreq_policy *policy)
{
	struct mi_cpu_limit *lim = &cpu_limit[policy->cpu];
	struct cpufreq_frequency_table *pos;
	unsigned int highest = 0, lowest = UINT_MAX;

	if (!policy->freq_table)
		return;

	cpufreq_for_each_valid_entry(pos, policy->freq_table) {
		highest = max(highest, pos->frequency);
		lowest = min(lowest, pos->frequency);
	}
	if (!highest)
		return;

	mutex_lock(&cpu_limit_lock);
	if (!lim->policy &&
	    freq_qos_add_request(&policy->constraints, &lim->req, FREQ_QOS_MAX,
				 highest) >= 0) {
		lim->policy = policy;
		lim->lowest = lowest;
	}
	mutex_unlock(&cpu_limit_lock);
}

static void mi_thermal_policy_remove(struct cpufreq_policy *policy)
{
	int cpu;

	mutex_lock(&cpu_limit_lock);
	for_each_possible_cpu(cpu) {
		if (cpu_limit[cpu].policy != policy)
			continue;
		freq_qos_remove_request(&cpu_limit[cpu].req);
		cpu_limit[cpu].policy = NULL;
	}
	mutex_unlock(&cpu_limit_lock);
}

static int mi_thermal_policy_event(struct notifier_block *nb,
				   unsigned long event, void *data)
{
	if (event == CPUFREQ_CREATE_POLICY)
		mi_thermal_policy_add(data);
	else if (event == CPUFREQ_REMOVE_POLICY)
		mi_thermal_policy_remove(data);

	return NOTIFY_OK;
}

static struct notifier_block mi_thermal_policy_nb = {
	.notifier_call = mi_thermal_policy_event,
};

static ssize_t cpu_limits_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	return 0;
}

/* "cpu<first cpu of the cluster> <max kHz>" */
static ssize_t cpu_limits_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t len)
{
	unsigned int cpu, max;
	int ret = 0;

	if (sscanf(buf, "cpu%u %u", &cpu, &max) != 2 || cpu >= nr_cpu_ids)
		return -EINVAL;

	mutex_lock(&cpu_limit_lock);
	/* As in the stock driver, a cap below the lowest step is ignored */
	if (cpu_limit[cpu].policy && max >= cpu_limit[cpu].lowest)
		ret = freq_qos_update_request(&cpu_limit[cpu].req,
					      min_t(unsigned int, max, INT_MAX));
	mutex_unlock(&cpu_limit_lock);

	return ret < 0 ? ret : len;
}
static DEVICE_ATTR_RW(cpu_limits);

#define MI_THERMAL_INT(_name, _init)					\
static atomic_t _name##_val = ATOMIC_INIT(_init);			\
static ssize_t _name##_show(struct device *dev,				\
			    struct device_attribute *attr, char *buf)	\
{									\
	return sysfs_emit(buf, "%d\n", atomic_read(&_name##_val));	\
}									\
static ssize_t _name##_store(struct device *dev,			\
			     struct device_attribute *attr,		\
			     const char *buf, size_t len)		\
{									\
	int val;							\
									\
	if (sscanf(buf, "%d", &val) != 1)				\
		return -EINVAL;						\
	atomic_set(&_name##_val, val);					\
	return len;							\
}									\
static struct device_attribute dev_attr_##_name =			\
	__ATTR(_name, 0664, _name##_show, _name##_store)

#define MI_THERMAL_STR(_name)						\
static char _name##_val[MI_THERMAL_STR_LEN];				\
static ssize_t _name##_show(struct device *dev,				\
			    struct device_attribute *attr, char *buf)	\
{									\
	ssize_t ret;							\
									\
	mutex_lock(&str_lock);						\
	ret = sysfs_emit(buf, "%s", _name##_val);			\
	mutex_unlock(&str_lock);					\
	return ret;							\
}									\
static ssize_t _name##_store(struct device *dev,			\
			     struct device_attribute *attr,		\
			     const char *buf, size_t len)		\
{									\
	mutex_lock(&str_lock);						\
	strscpy(_name##_val, buf, sizeof(_name##_val));			\
	mutex_unlock(&str_lock);					\
	return len;							\
}									\
static struct device_attribute dev_attr_##_name =			\
	__ATTR(_name, 0664, _name##_show, _name##_store)

MI_THERMAL_INT(temp_state, 0);
MI_THERMAL_INT(sconfig, -1);
MI_THERMAL_INT(balance_mode, 0);
MI_THERMAL_INT(market_download_limit, 0);
MI_THERMAL_INT(modem_limit, 0);
MI_THERMAL_INT(modem_rate, 0);
MI_THERMAL_INT(modem_level, 0);
MI_THERMAL_INT(poor_modem_limit, 0);
MI_THERMAL_INT(wifi_limit, 0);
MI_THERMAL_INT(flash_state, 0);
MI_THERMAL_INT(board_sensor_temp_comp, 0);
MI_THERMAL_INT(cpu_nolimit_temp, 0);
MI_THERMAL_INT(thermal_max_brightness, 0);
MI_THERMAL_STR(boost);
MI_THERMAL_STR(board_sensor_temp);
MI_THERMAL_STR(board_sensor_second_temp);
MI_THERMAL_STR(board_sensor_other_temp);
MI_THERMAL_STR(ambient_sensor_temp);

static ssize_t screen_state_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", READ_ONCE(screen_state));
}
static DEVICE_ATTR_RO(screen_state);

static ssize_t board_sensor_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%s", board_sensor);
}
static DEVICE_ATTR_RO(board_sensor);

static ssize_t ambient_sensor_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "ABT-SENSOR");
}
static DEVICE_ATTR_RO(ambient_sensor);

static struct attribute *mi_thermal_attrs[] = {
	&dev_attr_cpu_limits.attr,
	&dev_attr_temp_state.attr,
	&dev_attr_sconfig.attr,
	&dev_attr_balance_mode.attr,
	&dev_attr_market_download_limit.attr,
	&dev_attr_modem_limit.attr,
	&dev_attr_modem_rate.attr,
	&dev_attr_modem_level.attr,
	&dev_attr_poor_modem_limit.attr,
	&dev_attr_wifi_limit.attr,
	&dev_attr_flash_state.attr,
	&dev_attr_board_sensor_temp_comp.attr,
	&dev_attr_cpu_nolimit_temp.attr,
	&dev_attr_thermal_max_brightness.attr,
	&dev_attr_boost.attr,
	&dev_attr_board_sensor.attr,
	&dev_attr_board_sensor_temp.attr,
	&dev_attr_board_sensor_second_temp.attr,
	&dev_attr_board_sensor_other_temp.attr,
	&dev_attr_ambient_sensor.attr,
	&dev_attr_ambient_sensor_temp.attr,
	&dev_attr_screen_state.attr,
	NULL,
};
ATTRIBUTE_GROUPS(mi_thermal);

static void mi_thermal_panel_event(enum panel_event_notifier_tag tag,
				   struct panel_event_notification *event,
				   void *data)
{
	int state;

	if (!event || event->notif_data.early_trigger)
		return;

	switch (event->notif_type) {
	case DRM_PANEL_EVENT_UNBLANK:
		state = 1;
		break;
	case DRM_PANEL_EVENT_BLANK:
	case DRM_PANEL_EVENT_BLANK_LP:
		state = 0;
		break;
	default:
		return;
	}

	if (xchg(&screen_state, state) != state)
		sysfs_notify(&mi_thermal_dev->kobj, NULL, "screen_state");
}

static void mi_thermal_panel_work(struct work_struct *work);
static DECLARE_DELAYED_WORK(panel_work, mi_thermal_panel_work);

/* The panel probes late, and only one of the two listed panels is fitted */
static void mi_thermal_panel_work(struct work_struct *work)
{
	struct device_node *np = of_find_node_by_name(NULL, "thermal-screen");
	struct drm_panel *panel = NULL;
	int i, count;

	if (!np)
		return;

	count = of_count_phandle_with_args(np, "panel", NULL);
	for (i = 0; i < count && !panel; i++) {
		struct device_node *node = of_parse_phandle(np, "panel", i);

		panel = of_drm_find_panel(node);
		of_node_put(node);
		if (IS_ERR(panel))
			panel = NULL;
	}
	of_node_put(np);

	if (!panel) {
		if (count > 0 && panel_retries++ < PANEL_RETRY_MAX)
			schedule_delayed_work(&panel_work, 5 * HZ);
		else
			pr_warn("mi_thermal: no panel, screen_state stays 0\n");
		return;
	}

	panel_cookie = panel_event_notifier_register(
			PANEL_EVENT_NOTIFICATION_PRIMARY,
			PANEL_EVENT_NOTIFIER_CLIENT_THERMAL, panel,
			mi_thermal_panel_event, NULL);
	if (IS_ERR(panel_cookie))
		pr_err("mi_thermal: panel notifier: %ld\n",
		       PTR_ERR(panel_cookie));
}

static int __init mi_thermal_interface_init(void)
{
	struct class *class = thermal_get_class();
	struct cpufreq_policy *policy;
	struct device_node *np;
	int cpu, ret;

	if (!class)
		return -ENODEV;

	np = of_find_node_by_name(NULL, "thermal-message");
	if (np) {
		/* The live tree keeps the string, so the pointer stays valid */
		of_property_read_string(np, "board-sensor", &board_sensor);
		of_node_put(np);
	}

	mi_thermal_dev = device_create_with_groups(class, NULL, MKDEV(0, 0),
						   NULL, mi_thermal_groups,
						   "thermal_message");
	if (IS_ERR(mi_thermal_dev))
		return PTR_ERR(mi_thermal_dev);

	/* Policies made from here on come through the notifier */
	ret = cpufreq_register_notifier(&mi_thermal_policy_nb,
					CPUFREQ_POLICY_NOTIFIER);
	if (ret)
		pr_err("mi_thermal: cpufreq notifier: %d\n", ret);

	for_each_online_cpu(cpu) {
		policy = cpufreq_cpu_get(cpu);
		if (!policy)
			continue;
		if (policy->cpu == cpu)
			mi_thermal_policy_add(policy);
		cpufreq_cpu_put(policy);
	}

	schedule_delayed_work(&panel_work, 5 * HZ);
	return 0;
}
late_initcall(mi_thermal_interface_init);
