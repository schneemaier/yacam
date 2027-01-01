Content-type: text/html

<!DOCTYPE html>
<html lang='en'>
  <head>
    <title>$HOSTNAME YaCAM Video &amp; Audio Settings</title>
    <meta charset='utf-8'>
    <meta name='viewport' content='width=device-width,initial-scale=1,user-scalable=no'/>
$YACAM_CSS
  </head>
  <body>
    <div class='wrap'>
$YACAM_HEADER
      <h2>Video &amp; Audio Settings</h2>
      <form action='/cgi-bin/configsave' method='POST'>
        <input type='hidden' name='RETURN_TO' value='/cgi-bin/video'>

        <fieldset>
          <legend>Image Settings</legend>
          <table class='cfg'>
            <tr>
              <td>Flip video vertically:</td>
              <td><select id='NFLIP_VERTICAL' name='NFLIP_VERTICAL'>
                <option value='0'$NFV0>Disabled</option>
                <option value='1'$NFV1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Flip video horizontally:</td>
              <td><select id='NFLIP_HORIZONTAL' name='NFLIP_HORIZONTAL'>
                <option value='0'$NFH0>Disabled</option>
                <option value='1'$NFH1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Enable timestamp:</td>
              <td><select id='NTIMESTAMP' name='NTIMESTAMP'>
                <option value='0'$NTS0>Disabled</option>
                <option value='1'$NTS1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>24 hour time:</td>
              <td><select id='NTIME_24' name='NTIME_24'>
                <option value='0'$N240>Disabled</option>
                <option value='1'$N241>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Timestamp location:</td>
              <td><select id='NTIME_LOCATION' name='NTIME_LOCATION'>
                <option value='0'$NTIME0>Top Left</option>
                <option value='1'$NTIME1>Top Right</option>
                <option value='2'$NTIME2>Bottom Left</option>
                <option value='3'$NTIME3>Bottom Right</option>
              </select></td>
            </tr>
            <tr>
              <td>Enable autonight:</td>
              <td><select id='NAUTONIGHT' name='NAUTONIGHT'>
                <option value='0'$NAN0>Disabled</option>
                <option value='1'$NAN1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Enable IR LED:</td>
              <td><select id='NIRLED' name='NIRLED'>
                <option value='0'$NAL0>Disabled</option>
                <option value='1'$NAL1>Enabled</option>
              </select></td>
            </tr>
          </table>
        </fieldset>

        <fieldset>
          <legend>Enabled Streams</legend>
          <table class='cfg'>
            <tr>
              <td>RTSP Main Stream:</td>
              <td><select id='NENABLE_MAIN_RTSP' name='NENABLE_MAIN_RTSP'>
                <option value='0'$NRM0>Disabled</option>
                <option value='1'$NRM1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>MJPEG Stream:</td>
              <td><select id='NENABLE_MJPEG' name='NENABLE_MJPEG'>
                <option value='0'$NM0>Disabled</option>
                <option value='1'$NM1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>RTSP Sub Stream:</td>
              <td><select id='NENABLE_SUB_RTSP' name='NENABLE_SUB_RTSP'>
                <option value='0'$NRS0>Disabled</option>
                <option value='1'$NRS1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Frame Rate (FPS):</td>
              <td><select id='NFPS' name='NFPS'>
                <option value='10'$NFPS10>10</option>
                <option value='15'$NFPS15>15</option>
                <option value='20'$NFPS20>20</option>
                <option value='25'$NFPS25>25</option>
              </select></td>
            </tr>
            <tr>
              <td>RTSP Audio:</td>
              <td><select id='NENABLE_AUDIO' name='NENABLE_AUDIO'>
                <option value='0'$NEAUD0>Disabled</option>
                <option value='1'$NEAUD1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Stream authentication:</td>
              <td><select id='NENABLE_AUTH' name='NENABLE_AUTH'>
                <option value='0'$NAU0>Disabled</option>
                <option value='1'$NAU1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Username:</td>
              <td><input type='text' name='NUSERNAME' value='$USERNAME' placeholder=''></td>
            </tr>
            <tr>
              <td>Password:</td>
              <td><input type='text' name='NPASSWORD' value='$PASSWORD' placeholder=''></td>
            </tr>
          </table>
        </fieldset>

        <fieldset>
          <legend>Audio Settings</legend>
          <table class='cfg'>
            <tr>
              <td>RTSP Audio Codec:</td>
              <td><select id='NAUDIO_CODEC' name='NAUDIO_CODEC'>
                <option value='PCMU'$NACPCMU>G.711 u-law / PCMU (8 kHz - tinyCam/NVR)</option>
                <option value='PCMA'$NACPCMA>G.711 A-law / PCMA (8 kHz)</option>
                <option value='L16'$NACL16>Linear PCM / L16 (16 kHz uncompressed)</option>
              </select></td>
            </tr>
            <tr>
              <td>Audio Gain:</td>
              <td><select id='NAUDIO_GAIN' name='NAUDIO_GAIN'>
                <option value='auto'$NAGAUTO>Auto (AGC)</option>
                <option value='25'$NAG25>Low (25%)</option>
                <option value='50'$NAG50>Medium (50%)</option>
                <option value='75'$NAG75>High (75%)</option>
                <option value='90'$NAG90>Very High (90%)</option>
                <option value='100'$NAG100>Max (100%)</option>
              </select></td>
            </tr>
            <tr>
              <td>AGC Max Limit:</td>
              <td><select id='NAUDIO_AGC_MAX' name='NAUDIO_AGC_MAX'>
                <option value='25'$NAGM25>Low (25% / +17dB)</option>
                <option value='50'$NAGM50>Medium (50% / +22dB)</option>
                <option value='75'$NAGM75>High (75% / +27dB)</option>
                <option value='100'$NAGM100>Max (100% / +32dB)</option>
              </select></td>
            </tr>
            <tr>
              <td>Speaker Volume:</td>
              <td><select id='NSPEAKER_VOLUME' name='NSPEAKER_VOLUME'>
                <option value='0'$NSV0>Muted (0%)</option>
                <option value='25'$NSV25>Low (25%)</option>
                <option value='50'$NSV50>Medium (50%)</option>
                <option value='70'$NSV70>Normal (70%)</option>
                <option value='85'$NSV85>High (85%)</option>
                <option value='100'$NSV100>Max (100%)</option>
              </select></td>
            </tr>
            <tr>
              <td>System Event Sounds:</td>
              <td><select id='NENABLE_EVENT_SOUNDS' name='NENABLE_EVENT_SOUNDS'>
                <option value='0'$NEVS0>Disabled</option>
                <option value='1'$NEVS1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Live Talkback (Port $TALKBACK_PORT):</td>
              <td><select id='NENABLE_TALKBACK' name='NENABLE_TALKBACK'>
                <option value='0'$NETB0>Disabled</option>
                <option value='1'$NETB1>Enabled</option>
              </select></td>
            </tr>
          </table>
        </fieldset>

        <fieldset>
          <legend>Actions</legend>
          <button class='bgrn' type='submit' name='SUBMIT' onclick='return confirm("Are you sure to save changes?")'>Save Changes</button>
        </fieldset>
      </form>
    </div>
  </body>
</html>
