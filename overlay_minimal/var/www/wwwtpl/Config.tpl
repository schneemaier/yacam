Content-type: text/html

<!DOCTYPE html>
<html lang='en'>
  <head>
    <title>$HOSTNAME YaCAM Setup</title>
    <meta charset='utf-8'>
    <meta name='viewport' content='width=device-width,initial-scale=1,user-scalable=no'/>
$YACAM_CSS
  </head>
  <body>
    <div class='wrap'>
$YACAM_HEADER
      <h2>Set YaCAM parameters</h2>
      <form action='/cgi-bin/configsave' method='POST'>
        <input type='hidden' name='RETURN_TO' value='/cgi-bin/config'>
        <datalist id='timezone_list'></datalist>

        <fieldset>
          <legend>Network Settings</legend>
          <table class='cfg'>
            <tr>
              <td>Hostname:</td>
              <td><input type='text' name='NHOSTNAME' value='$HOSTNAME' placeholder=''></td>
            </tr>
            <tr>
              <td>Wifi SSID:</td>
              <td><input type='text' name='WIFINAME' value='$NETNAME' placeholder=''></td>
            </tr>
            <tr>
              <td>Wifi PSK:</td>
              <td><input type='text' name='WIFIPSK' value='$NETPW' placeholder=''></td>
            </tr>
            <tr>
              <td>Hidden SSID:</td>
              <td><select id='WHIDDEN' name='WHIDDEN'>
                <option value='0'$HID0>Disabled</option>
                <option value='1'$HID1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Use Assigned MAC:</td>
              <td><select id='WWIFIMAC' name='WWIFIMAC'>
                <option value='0'$WMC0>Disabled</option>
                <option value='1'$WMC1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>NTP Server:</td>
              <td><input type='text' name='NNTPSERVER' value='$NTPSERVER' placeholder=''></td>
            </tr>
            <tr>
              <td>Timezone:</td>
              <td><input type='text' name='NTIMEZONE' value='$TIMEZONE' placeholder='' list='timezone_list'></td>
            </tr>
          </table>
        </fieldset>

        <fieldset>
          <legend>Webadmin Settings</legend>
          <table class='cfg'>
            <tr>
              <td>Enable web password:</td>
              <td><select id='NHTTPPROT' name='NHTTPPROT'>
                <option value='0'$NHP0>Disabled</option>
                <option value='1'$NHP1>Enabled</option>
              </select></td>
            </tr>
            <tr>
              <td>Username:</td>
              <td><input type='text' name='NHTTPUSER' value='$HTTPUSER' placeholder=''></td>
            </tr>
            <tr>
              <td>Password:</td>
              <td><input type='text' name='NHTTPPWD' value='$HTTPPWD' placeholder=''></td>
            </tr>
          </table>
        </fieldset>

        <fieldset>
          <legend>Custom Scripts</legend>
          <table class='cfg'>
            <tr>
              <td>Enable Custom scripts:</td>
              <td><select id='NENABLE_SCRIPTS' name='NENABLE_SCRIPTS'>
                <option value='0'$NES0>Disabled</option>
                <option value='1'$NES1>Enabled</option>
              </select></td>
            </tr>
          </table>
        </fieldset>

        <fieldset>
          <legend>Actions</legend>
          <button class='bgrn' type='submit' name='SUBMIT' onclick='return confirm("Are you sure to save changes?")'>Save Changes</button>
          <button class='bred' type='button' name='REBOOT' onclick='reboot()'>Reboot</button>
          <button class='bred' type='button' name='FACTORYRESET' onclick='factoryReset("N")'>Factory Reset</button>
          <button class='bred' type='button' name='FACTORYRESETW' onclick='factoryReset("W")'>Factory Reset, keep WiFi</button>
        </fieldset>
      </form>
    </div>
    <script src='/js/timezone.js'></script>
    <script>
      function reboot() {
        if (confirm("Are you sure?") == true) {
          window.open('/cgi-bin/camreboot','_self');
        }
      }
      function factoryReset(WIFI) {
        if (WIFI == "W") {
          txt="Reset, but keep WiFi settings?";
        }
        else
        {
          txt="Reset every settings?";
        }
        if (confirm(txt) == true) {
          window.open('/cgi-bin/camreset?WIFI='+WIFI,'_self');
        }
      }
      const timezonelist = document.getElementById("timezone_list");
      timezonelist.innerHTML = "";
      TimeZone.forEach(function (tz) {
        const opt = document.createElement("option");
        opt.value = tz.name;
        timezonelist.appendChild(opt);
      });
    </script>
  </body>
</html>
