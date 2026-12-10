/*
 * Checkpoint 1 - Basic Acquisition and Buffering (Extended Approach: Celsius)
 * Note: ADC setup adapted from Zephyr ADC sample; multi-thread pipeline
 * and timer structure generated with AI assistance.
 */

#include <zephyr/kernel.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/logging/log.h>
/* NEW: Added printk to output clean CSV lines over UART */
#include <zephyr/sys/printk.h>

/* NEW: Compile-time configuration for sampling rate, queue size, and threads */
#define SAMPLING_PERIOD_MS  1000   /* Sampling period in ms (1000, 100, 20, or 5) */
#define RAW_QUEUE_SIZE      16     /* Max number of samples stored in the bounded queue */
#define STACK_SIZE          1024   /* Stack memory allocated for each thread */
#define SAMPLING_PRIO       2      /* Higher priority (lower number) for data acquisition */
#define PRINT_PRIO          5      /* Lower priority for UART printing */

/* UNCHANGED: Gets the ADC channel configuration from app.overlay */
static const struct adc_dt_spec adc_channel = ADC_DT_SPEC_GET(DT_PATH(zephyr_user));

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

/* NEW: Data structure to store each sample (size = 12 bytes, 4-byte aligned) */
struct raw_sample {
	uint32_t seq;          /* Sample sequence number */
	uint32_t t_sample_us;  /* Acquisition timestamp in microseconds */
	int16_t adc_raw;       /* Raw value read from the ADC */
	int16_t temp_c_x100;   /* Temperature in Celsius x 100 (e.g. 2250 = 22.50 C) */
};

/* NEW: Bounded message queue (FIFO) to pass samples safely between threads */
K_MSGQ_DEFINE(raw_q, sizeof(struct raw_sample), RAW_QUEUE_SIZE, 4);

/* NEW: Binary semaphore used to wake up the sampling thread periodically */
K_SEM_DEFINE(sample_sem, 0, 1);

/* NEW: Timer callback executed every SAMPLING_PERIOD_MS to release the semaphore */
static void sample_timer_cb(struct k_timer *timer_id)
{
	ARG_UNUSED(timer_id);
	k_sem_give(&sample_sem);
}

/* NEW: Hardware timer to trigger periodic sampling without cumulative time drift */
K_TIMER_DEFINE(sample_timer, sample_timer_cb, NULL);

/* NEW: Counter to track how many samples were dropped when the queue was full */
static volatile uint32_t raw_overflows = 0;

/* MOVED: Moved from main() to global scope so sampling_thread can access the ADC buffer */
static int16_t adc_buf;
static struct adc_sequence sequence = {
	.buffer = &adc_buf,
	.buffer_size = sizeof(adc_buf),
};

/* NEW: Producer thread that periodically reads the ADC, converts to Celsius, and queues samples */
static void sampling_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	uint32_t seq = 0;
	int32_t val_mv;
	struct raw_sample sample;

	while (1) {
		/* Wait until the periodic timer gives the semaphore */
		k_sem_take(&sample_sem, K_FOREVER);

		/* Read one raw sample from the ADC */
		int err = adc_read(adc_channel.dev, &sequence);
		if (err < 0) {
			LOG_ERR("Could not read (%d)", err);
			continue;
		}

		/* Convert raw ADC reading to millivolts using devicetree calibration */
		val_mv = adc_buf;
		err = adc_raw_to_millivolts_dt(&adc_channel, &val_mv);
		if (err < 0) {
			LOG_WRN("Value in mV not available");
			continue;
		}

		/* Fill sample fields: sequence, uptime timestamp in us, raw ADC, and Celsius x 100 */
		sample.seq = seq++;
		sample.t_sample_us = (uint32_t)k_ticks_to_us_floor64(k_uptime_ticks());
		sample.adc_raw = adc_buf;
		/* MCP9700 formula: T(C) = (mV - 500) / 10  =>  T(C) * 100 = (mV - 500) * 10 */
		sample.temp_c_x100 = (int16_t)((val_mv - 500) * 10);

		/* Put sample in queue without blocking; drop and count if queue is full */
		if (k_msgq_put(&raw_q, &sample, K_NO_WAIT) != 0) {
			raw_overflows++;
		}
	}
}

/* NEW: Consumer thread that reads samples from raw_q and prints them over UART */
static void print_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	struct raw_sample sample;

	while (1) {
		/* Sleep until a sample arrives in the queue */
		k_msgq_get(&raw_q, &sample, K_FOREVER);

		/* Print CSV line: RAW,<seq>,<t_sample_us>,<adc_raw>,<temp_c_x100> */
		printk("RAW,%u,%u,%d,%d\n",
		       sample.seq, sample.t_sample_us, sample.adc_raw, sample.temp_c_x100);
	}
}

/* NEW: Statically create and start both RTOS threads at boot */
K_THREAD_DEFINE(sampling_tid, STACK_SIZE, sampling_thread, NULL, NULL, NULL,
		SAMPLING_PRIO, 0, 0);
K_THREAD_DEFINE(print_tid, STACK_SIZE, print_thread, NULL, NULL, NULL,
		PRINT_PRIO, 0, 0);

int main(void)
{
	int err;

	/* UNCHANGED: Check if the ADC hardware peripheral is ready */
	if (!adc_is_ready_dt(&adc_channel)) {
		LOG_ERR("ADC controller device %s not ready", adc_channel.dev->name);
		return 0;
	}

	/* UNCHANGED: Configure the ADC channel parameters from devicetree */
	err = adc_channel_setup_dt(&adc_channel);
	if (err < 0) {
		LOG_ERR("Could not setup channel (%d)", err);
		return 0;
	}

	/* UNCHANGED: Initialize the ADC sequence structure */
	err = adc_sequence_init_dt(&adc_channel, &sequence);
	if (err < 0) {
		LOG_ERR("Could not initialize sequence (%d)", err);
		return 0;
	}

	/*
	 * CHANGED: Removed the while(1) loop and k_msleep() from main().
	 * Start the periodic timer now that the ADC is ready, and let main() exit cleanly.
	 */
	k_timer_start(&sample_timer, K_MSEC(SAMPLING_PERIOD_MS), K_MSEC(SAMPLING_PERIOD_MS));

	return 0;
}