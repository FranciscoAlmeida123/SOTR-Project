#include <zephyr/kernel.h>
#include <zephyr/drivers/adc.h>

//Gets the information defined in the app.overlay an gets it availabel in the C code
static const struct adc_dt_spec adc_channel = ADC_DT_SPEC_GET(DT_PATH(zephyr_user));

int main(void)
{
        //buffer size for the ADC convertion
	int16_t buf;
	struct adc_sequence sequence = {
		.buffer = &buf,
		/* buffer size in bytes, not number of samples */
		.buffer_size = sizeof(buf),
		//Optional
		//.calibrate = true,
	};

        //check if the ADC peripheral is ready
        if (!adc_is_ready_dt(&adc_channel)) {
	        LOG_ERR("ADC controller devivce %s not ready", adc_channel.dev->name);
	        return 0;
        }

        //Setup the channel
        err = adc_channel_setup_dt(&adc_channel);
        if (err < 0) {
	        LOG_ERR("Could not setup channel #%d (%d)", 0, err);
	        return 0;
        }

        //initialize the ADC sequence
        err = adc_sequence_init_dt(&adc_channel, &sequence);
	if (err < 0) {
		LOG_ERR("Could not initalize sequnce");
		return 0;
	}
        while(1){
                k_msleep(1000);
                //Reading a sample
                err = adc_read(adc_channel.dev, &sequence);
	        if (err < 0) {
	        	LOG_ERR("Could not read (%d)", err);
	        	continue;
	        }

                //Convert the raw reading to millivolts
                err = adc_raw_to_millivolts_dt(&adc_channel, &val_mv);
                /* conversion to mV may not be supported, skip if not */
                if (err < 0) {
	                LOG_WRN(" (value in mV not available)\n");
	        } 
                //Convert the milivolts to Celsius
                //Using 10.0f to preserve decimal places
                Val_C=(val_mv - 500) / 10.0f;

                LOG_INF("Temperature = %.1f Celsius", Val_C); //One decimal place

        }
        


        return 0;
}
